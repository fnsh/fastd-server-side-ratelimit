#include <endian.h>
#include <string.h>
#include <stdint.h>
#include <arpa/inet.h>

#include "log.h"
#include "server-side-ratelimit.h"

#define SHAPER_STATE_STRING(state) ((state) ? "enabled" : "disabled")

int ssr_packet_handle_print_shaper_state(struct ssr_state *state)
{
	ssr_log(LOG_INFO, "Current shaper state (Local):");
	ssr_log(LOG_INFO, "  Downstream: %u kbps (%s)", state->downstream_configured,
		SHAPER_STATE_STRING(!state->configured.downstream_shaping_disabled));
	ssr_log(LOG_INFO, "  Upstream: %u kbps (%s)", state->upstream_configured,
		SHAPER_STATE_STRING(!state->configured.upstream_shaping_disabled));
	ssr_log(LOG_INFO, "Current shaper state (Remote):");
	ssr_log(LOG_INFO, "  Downstream: %u kbps (%s)", ntohl(state->last_server_packet.downstream_configured),
		SHAPER_STATE_STRING(!(ntohl(state->last_server_packet.global_configuration_flags) & SSR_GCF_SERVER_DISABLE_DOWNSTREAM_SHAPING)));
	ssr_log(LOG_INFO, "  Upstream: %u kbps (%s)", ntohl(state->last_server_packet.upstream_configured),
		SHAPER_STATE_STRING(!(ntohl(state->last_server_packet.global_configuration_flags) & SSR_GCF_SERVER_DISABLE_UPSTREAM_SHAPING)));
	ssr_log(LOG_INFO, "Local shaper target (Set by Server):");
	ssr_log(LOG_INFO, "  Downstream: %u kbps", state->downstream_target);
	ssr_log(LOG_INFO, "  Upstream: %u kbps", state->upstream_target);
	ssr_log(LOG_INFO, "Shaper limits (Local):");
	ssr_log(LOG_INFO, "  Downstream: %u kbps - %u kbps", state->config.downstream_min, state->config.downstream_max);
	ssr_log(LOG_INFO, "  Upstream: %u kbps - %u kbps", state->config.upstream_min, state->config.upstream_max);
	ssr_log(LOG_INFO, "Shaper limits (Remote):");
	ssr_log(LOG_INFO, "  Downstream: %u kbps - %u kbps", ntohl(state->last_server_packet.downstream_min), ntohl(state->last_server_packet.downstream_max));
	ssr_log(LOG_INFO, "  Upstream: %u kbps - %u kbps", ntohl(state->last_server_packet.upstream_min), ntohl(state->last_server_packet.upstream_max));
	return 0;
}

#undef SHAPER_STATE_STRING

int ssr_packet_handle_receive(struct ssr_state *state, struct ssr_packet_v1 *packet)
{
	// Extract Rate information and apply
	uint32_t downstream_target = ntohl(packet->downstream_target);
	uint32_t upstream_target = ntohl(packet->upstream_target);
	uint32_t global_configuration_flags = ntohl(packet->global_configuration_flags);
	uint32_t downstream_configured_new = downstream_target;
	uint32_t upstream_configured_new = upstream_target;
	int update_remote = 0;
	int update_local = state->rate_update_force;

	state->downstream_target = downstream_target;
	state->upstream_target = upstream_target;

	if (global_configuration_flags & SSR_GCF_CLIENT_DISABLE_DOWNSTREAM_SHAPING ||
	    state->config.disable_shaping.local.downstream) {
		downstream_configured_new = 0;
		state->configured.downstream_shaping_disabled = true;
	} else if (state->config.downstream_min) {
		// Check if this is within configured limits
		if (downstream_configured_new < state->config.downstream_min) {
			downstream_configured_new = state->config.downstream_min;
		} else if (downstream_configured_new > state->config.downstream_max) {
			downstream_configured_new = state->config.downstream_max;
		}
		state->configured.downstream_shaping_disabled = false;
	}

	if (global_configuration_flags & SSR_GCF_CLIENT_DISABLE_UPSTREAM_SHAPING ||
	    state->config.disable_shaping.local.upstream) {
		upstream_configured_new = 0;
		state->configured.upstream_shaping_disabled = true;
	} else if (state->config.upstream_min) {
		// Check if this is within configured limits
		if (upstream_configured_new < state->config.upstream_min) {
			upstream_configured_new = state->config.upstream_min;
		} else if (upstream_configured_new > state->config.upstream_max) {
			upstream_configured_new = state->config.upstream_max;
		}
		state->configured.upstream_shaping_disabled = false;
	}

	/* GCF changed? */
	if (state->last_server_packet.global_configuration_flags != global_configuration_flags)
		update_local = 1;

	/* Local rate changed? */
	if (state->downstream_configured != downstream_configured_new ||
	    state->upstream_configured != upstream_configured_new)
		update_local = 1;

	/* Remote rate changed? */
	if (state->last_server_packet.downstream_configured != packet->downstream_configured ||
	    state->last_server_packet.upstream_configured != packet->upstream_configured)
		update_remote = 1;

	/* Remote target changed? */
	if (state->last_server_packet.downstream_target != packet->downstream_target ||
	    state->last_server_packet.upstream_target != packet->upstream_target)
		update_remote = 1;

	/* Remote limits changed? */
	if (state->last_server_packet.downstream_min != packet->downstream_min ||
	    state->last_server_packet.downstream_max != packet->downstream_max ||
	    state->last_server_packet.upstream_min != packet->upstream_min ||
	    state->last_server_packet.upstream_max != packet->upstream_max)
		update_remote = 1;

	state->downstream_configured = downstream_configured_new;
	state->upstream_configured = upstream_configured_new;

	/* Save the last received server packet */
	memcpy(&state->last_server_packet, packet, sizeof(*packet));

	/* Dump current parameters for updates on both ends*/
	if (update_local || update_remote)
		ssr_packet_handle_print_shaper_state(state);

	/* Update local shaper if deemed necessary */
	if (update_local)
		return ssr_limit_apply(state, downstream_configured_new, upstream_configured_new);

	return 0;
}

static int ssr_packet_build(struct ssr_state *state, struct ssr_packet_v1 *packet)
{
	memset(packet, 0, sizeof(*packet));
	packet->version = SSR_PROTOCOL_VERSION;
	packet->sequence_number = htonl(state->communication_sequence_number++);

	/* Rates */
	packet->downstream_target = htonl(state->downstream_target);
	packet->downstream_configured = htonl(state->downstream_configured);
	packet->downstream_min = htonl(state->config.downstream_min);
	packet->downstream_max = htonl(state->config.downstream_max);
	packet->upstream_target = htonl(state->upstream_target);
	packet->upstream_configured = htonl(state->upstream_configured);
	packet->upstream_min = htonl(state->config.upstream_min);
	packet->upstream_max = htonl(state->config.upstream_max);

	/* Global configuration flags */
	uint32_t global_configuration_flags = 0;
	if (state->configured.downstream_shaping_disabled)
		global_configuration_flags |= SSR_GCF_CLIENT_DISABLE_DOWNSTREAM_SHAPING;
	if (state->configured.upstream_shaping_disabled)
		global_configuration_flags |= SSR_GCF_CLIENT_DISABLE_UPSTREAM_SHAPING;
	if (state->config.disable_shaping.remote.downstream)
		global_configuration_flags |= SSR_GCF_SERVER_DISABLE_DOWNSTREAM_SHAPING;
	if (state->config.disable_shaping.remote.upstream)
		global_configuration_flags |= SSR_GCF_SERVER_DISABLE_UPSTREAM_SHAPING;
	packet->global_configuration_flags = htonl(global_configuration_flags);

	/* System state */
	packet->load1 = state->system_state.load1;
	packet->load5 = state->system_state.load5;
	packet->load15 = state->system_state.load15;
	
	/* Machine information */
	packet->machine_information.cpu_core_count = state->system_state.cpu_count;
	strncpy(packet->machine_information.target, state->system_state.target, sizeof(packet->machine_information.target) - 1);
	packet->machine_information.target[sizeof(packet->machine_information.target) - 1] = '\0';
	strncpy(packet->machine_information.subtarget, state->system_state.subtarget, sizeof(packet->machine_information.subtarget) - 1);
	packet->machine_information.subtarget[sizeof(packet->machine_information.subtarget) - 1] = '\0';
	strncpy(packet->machine_information.model_name, state->system_state.model_name, sizeof(packet->machine_information.model_name) - 1);
	packet->machine_information.model_name[sizeof(packet->machine_information.model_name) - 1] = '\0';

	/* Network statistics */
	packet->pkts_sent = htobe64(state->system_state.pkts_sent);
	packet->kbs_sent = htobe64(state->system_state.kbytes_sent);
	packet->pkts_recv = htobe64(state->system_state.pkts_recv);
	packet->kbs_recv = htobe64(state->system_state.kbytes_recv);
	return 0;
}

int ssr_packet_handle_send(struct ssr_state *state)
{
	struct ssr_packet_v1 packet =  {};
	int ret;

	ret = ssr_packet_build(state, &packet);
	if (ret < 0) {
		ssr_log(LOG_ERR, "Failed to build packet");
		return -1;
	}

	ssr_communication_send(state, &packet);
}