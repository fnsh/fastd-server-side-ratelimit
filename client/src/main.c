#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/wait.h>
#include <time.h>
#include <errno.h>

#include <arpa/inet.h>
#include <net/if.h>

#include "log.h"
#include "server-side-ratelimit.h"
#include <getopt.h>
#include <endian.h>


int ssr_validate_config(struct ssr_config *config)
{
	if (config->downstream_max && config->downstream_min > config->downstream_max) {
		ssr_log(LOG_ERR, "Downstream min cannot be greater than max");
		return -1;
	}
	if (config->upstream_max && config->upstream_min > config->upstream_max) {
		ssr_log(LOG_ERR, "Upstream min cannot be greater than max");
		return -1;
	}

	if (config->interval_seconds <= 0) {
		ssr_log(LOG_ERR, "Interval seconds must be greater than 0");
		return -1;
	}

	return 0;
}

int ssr_loop_usleep(int usec)
{
	struct timespec req, rem;
	req.tv_sec = usec / 1000000;
	req.tv_nsec = (usec % 1000000) * 1000;
	while (nanosleep(&req, &rem) < 0) {
		if (errno == EINTR) {
			req = rem;
		} else {
			ssr_log_errno(LOG_ERR, errno, "nanosleep");
			return -1;
		}
	}
	return 0;
}

int ssr_run_loop(struct ssr_state *state)
{
	while (1) {
		struct ssr_packet_v1 packet;

		ssr_loop_usleep(50000);

		ssr_status_socket_handle_query(state);

		if (ssr_communication_check_health(state) < 0) {
			sleep(1);
			continue;
		}

		if (state->communication_last_send_time + state->config.interval_seconds < time(NULL)) {
			state->communication_last_send_time = time(NULL);

			if (ssr_system_update_state(state) < 0) {
				ssr_log(LOG_ERR, "Failed to update system state");
				continue;
			}

			ssr_packet_handle_send(state);
		}
		
		if (ssr_communication_receive(state, &packet) == 0) {
			ssr_packet_handle_receive(state, &packet);
		}
	}
}

int main(int argc, char *argv[])
{
	struct ssr_state state;

	/* defaults */
	memset(&state, 0, sizeof(state));
	state.communication_socket = -1;
	state.status_socket = -1;

	static struct option longopts[] = {
		{"interface", required_argument, NULL, 'i'},
		{"disable-shaping", required_argument, NULL, 'f'},
		{"script", required_argument, NULL, 'p'},
		{"target", required_argument, NULL, 't'},
		{"subtarget", required_argument, NULL, 's'},
		{"model-name", required_argument, NULL, 'm'},
		{"downstream-min", required_argument, NULL, 'a'},
		{"downstream-max", required_argument, NULL, 'b'},
		{"upstream-min", required_argument, NULL, 'c'},
		{"upstream-max", required_argument, NULL, 'd'},
		{"interval", required_argument, NULL, 'n'},
		{"status-socket", required_argument, NULL, 'o'},
		{"log-syslog", no_argument, NULL, 'l'},
		{"log-level", required_argument, NULL, 'v'},
		{NULL, 0, NULL, 0}
	};
	int log_destination = SSR_LOG_DEST_STDERR;
	int log_level = LOG_INFO;
	int ret = 0;

	int opt;
	while ((opt = getopt_long(argc, argv, "", longopts, NULL)) != -1) {
		switch (opt) {
		case 'i':
			state.config.ratelimit_ifname = optarg;
			break;
		case 'a':
			state.config.downstream_min = strtoul(optarg, NULL, 10);
			break;
		case 'b':
			state.config.downstream_max = strtoul(optarg, NULL, 10);
			break;
		case 'c':
			state.config.upstream_min = strtoul(optarg, NULL, 10);
			break;
		case 'd':
			state.config.upstream_max = strtoul(optarg, NULL, 10);
			break;
		case 'f':
			if (strcmp(optarg, "local-downstream") == 0) {
				state.config.disable_shaping.local.downstream = true;
			} else if (strcmp(optarg, "local-upstream") == 0) {
				state.config.disable_shaping.local.upstream = true;
			} else if (strcmp(optarg, "remote-downstream") == 0) {
				state.config.disable_shaping.remote.downstream = true;
			} else if (strcmp(optarg, "remote-upstream") == 0) {
				state.config.disable_shaping.remote.upstream = true;
			} else {
				fprintf(stderr, "Unknown disable-shaping option: %s\n", optarg);
				return 1;
			}
			break;
		case 'm':
			strncpy(state.system_state.model_name, optarg, sizeof(state.system_state.model_name) - 1);
			state.system_state.model_name[sizeof(state.system_state.model_name) - 1] = '\0';
			break;
		case 'n':
			state.config.interval_seconds = strtoul(optarg, NULL, 10);
			break;
		case 't':
			strncpy(state.system_state.target, optarg, sizeof(state.system_state.target) - 1);
			state.system_state.target[sizeof(state.system_state.target) - 1] = '\0';
			break;
		case 's':
			strncpy(state.system_state.subtarget, optarg, sizeof(state.system_state.subtarget) - 1);
			state.system_state.subtarget[sizeof(state.system_state.subtarget) - 1] = '\0';
			break;
		case 'p':
			state.config.script = optarg;
			break;
		case 'o':
			state.config.status_socket_path = optarg;
			break;
		case 'l':
			log_destination = SSR_LOG_DEST_SYSLOG;
			break;
		case 'v':
			if (ssr_log_parse_level(optarg, &log_level) < 0) {
				fprintf(stderr, "Unknown log level: %s\n", optarg);
				return 1;
			}
			break;
		default:
			fprintf(stderr, "Usage: %s --interface IFNAME --script SCRIPT --downstream-min N --downstream-max N --upstream-min N --upstream-max N --target TARGET --subtarget SUBTARGET [--socket PATH] [--log-syslog] [--log-level LEVEL]\n", argv[0]);
			return 1;
		}
	}

	ssr_log_init(log_destination, log_level);

	if (ssr_validate_config(&state.config) < 0) {
		ret = 1;
		goto out;
	}

	if (ssr_status_socket_init(&state) < 0) {
		ret = 1;
		goto out;
	}

	// Disable shaping initially
	ssr_limit_apply(&state, 0, 0);

	ret = ssr_run_loop(&state);
out:
	ssr_status_socket_close(&state);
	ssr_communication_close(&state);
	ssr_log_close();
	return ret;
}
