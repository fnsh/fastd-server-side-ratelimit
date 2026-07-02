#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <sys/wait.h>

#include "log.h"
#include "server-side-ratelimit.h"

struct ssr_script_env {
	char envname[32];
	char *value;
};

int ssr_limit_apply(struct ssr_state *state, uint32_t downstream_rate, uint32_t upstream_rate)
{
	// Prepare Environment variables for script
	char downstream_str[16];
	char upstream_str[16];
	struct ssr_script_env envs[] = {
		[0] = {"FSSRL_ROLE", "client"},
		[1] = {"FSSRL_TARGET_IF", state->config.ratelimit_ifname},
		[2] = {"FSSRL_DOWNSTREAM_RATE", downstream_str},
		[3] = {"FSSRL_UPSTREAM_RATE", upstream_str}
	};

	if (state->config.script == NULL) {
		ssr_log(LOG_ERR, "No script configured to apply rate limit");
		return -1;
	}

	snprintf(downstream_str, 16, "%u", downstream_rate);
	snprintf(upstream_str, 16, "%u", upstream_rate);

	for (int i = 0; i < sizeof(envs) / sizeof(envs[0]); i++) {
		setenv(envs[i].envname, envs[i].value, 1);
	}
	
	FILE *fp = popen(state->config.script, "r");
	int ret = -1;
	if (fp == NULL) {
		ssr_log_errno(LOG_ERR, errno, "popen");
	} else {
		ret = pclose(fp);
	}

	for (int i = 0; i < sizeof(envs) / sizeof(envs[0]); i++) {
		unsetenv(envs[i].envname);
	}
	if (ret < 0) {
		ssr_log_errno(LOG_ERR, errno, "pclose");
		return -1;
	} else if (WEXITSTATUS(ret) != 0) {
		ssr_log(LOG_ERR, "apply_rate.sh failed with exit code %d", WEXITSTATUS(ret));
		return -1;
	}

	state->rate_update_force = 0;
	return 0;
}
