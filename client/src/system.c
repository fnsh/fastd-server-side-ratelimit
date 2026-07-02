#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <sys/wait.h>
#include <errno.h>
#include <stdio.h>
#include <arpa/inet.h>
#include <net/if.h>

#include "log.h"
#include "server-side-ratelimit.h"


static int ssr_system_load_get(uint8_t *load1, uint8_t *load5, uint8_t *load15)
{
	FILE *fp = fopen("/proc/loadavg", "r");
	if (!fp) {
		perror("fopen");
		return -1;
	}

	float load1_f, load5_f, load15_f;
	if (fscanf(fp, "%f %f %f", &load1_f, &load5_f, &load15_f) != 3) {
		perror("fscanf");
		fclose(fp);
		return -1;
	}
	fclose(fp);

	*load1 = (uint8_t)(load1_f * 10);
	*load5 = (uint8_t)(load5_f * 10);
	*load15 = (uint8_t)(load15_f * 10);

	return 0;
}

static int ssr_system_interface_procfs_get(const char *ifname, const char *field, uint64_t *value)
{
	char path[256];
	snprintf(path, sizeof(path), "/sys/class/net/%s/statistics/%s", ifname, field);
	FILE *fp = fopen(path, "r");
	if (!fp) {
		perror("fopen");
		return -1;
	}
	if (fscanf(fp, "%lu", value) != 1) {
		perror("fscanf");
		fclose(fp);
		return -1;
	}
	fclose(fp);
	return 0;
}

static int ssr_system_traffic_get(const char *ifname, uint64_t *pkts_sent, uint64_t *kbytes_sent, uint64_t *pkts_recv, uint64_t *kbytes_recv)
{
	if (ssr_system_interface_procfs_get(ifname, "tx_packets", pkts_sent) < 0) {
		return -1;
	}
	if (ssr_system_interface_procfs_get(ifname, "tx_bytes", kbytes_sent) < 0) {
		return -1;
	}
	if (ssr_system_interface_procfs_get(ifname, "rx_packets", pkts_recv) < 0) {
		return -1;
	}
	if (ssr_system_interface_procfs_get(ifname, "rx_bytes", kbytes_recv) < 0) {
		return -1;
	}

	return 0;
}

int ssr_system_update_state(struct ssr_state *state)
{
	uint8_t load1, load5, load15;
	if (ssr_system_load_get(&load1, &load5, &load15) < 0) {
		return -1;
	}

	state->system_state.load1 = load1;
	state->system_state.load5 = load5;
	state->system_state.load15 = load15;

	/* Read number of CPU cores */
	state->system_state.cpu_count = sysconf(_SC_NPROCESSORS_ONLN);

	/* Read number of bytes and packets xferred */
	if (ssr_system_traffic_get(state->config.ratelimit_ifname, &state->system_state.pkts_sent, &state->system_state.kbytes_sent, &state->system_state.pkts_recv, &state->system_state.kbytes_recv) < 0) {
		return -1;
	}

	return 0;
}