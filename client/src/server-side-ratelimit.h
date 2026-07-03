
#ifndef SERVER_SIDE_RATELIMIT_H
#define SERVER_SIDE_RATELIMIT_H

#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include "packet.h"

#define SSR_PROTOCOL_VERSION 1

struct ssr_config {
	char *ratelimit_ifname;
	char *script;
	char *status_socket_path;

	int interval_seconds;

	struct {
		struct {
			uint32_t downstream;
			uint32_t upstream;
		} local;
		struct {
			uint32_t downstream;
			uint32_t upstream;
		} remote;
	} disable_shaping;

	uint32_t downstream_min;
	uint32_t downstream_max;
	uint32_t upstream_min;
	uint32_t upstream_max;
};

struct ssr_state {
	struct ssr_config config;

	struct {
		uint64_t pkts_sent;
		uint64_t kbytes_sent;

		uint64_t pkts_recv;
		uint64_t kbytes_recv;

		uint8_t load1;
		uint8_t load5;
		uint8_t load15;

		uint8_t cpu_count;
		char target[32];
		char subtarget[32];
		char model_name[32];
	} system_state;

	struct ssr_packet_v1 last_server_packet;

	int communication_socket;
	int status_socket;
	uint8_t communication_ok;
	uint32_t communication_sequence_number;
	int communication_scope_id;
	time_t communication_last_send_time;

	uint8_t rate_update_force;

	uint32_t downstream_target;
	uint32_t downstream_configured;
	uint32_t upstream_target;
	uint32_t upstream_configured;

	struct {
		bool upstream_shaping_disabled;
		bool downstream_shaping_disabled;
	} configured;
};

int ssr_communication_check_health(struct ssr_state *state);
int ssr_communication_send(struct ssr_state *state, struct ssr_packet_v1 *packet);
int ssr_communication_receive(struct ssr_state *state, struct ssr_packet_v1 *packet);
int ssr_communication_init(struct ssr_state *state);
int ssr_communication_close(struct ssr_state *state);

int ssr_status_socket_init(struct ssr_state *state);
int ssr_status_socket_handle_query(struct ssr_state *state);
int ssr_status_socket_close(struct ssr_state *state);

int ssr_limit_apply(struct ssr_state *state, uint32_t downstream_rate, uint32_t upstream_rate);

int ssr_system_update_state(struct ssr_state *state);

int ssr_packet_handle_receive(struct ssr_state *state, struct ssr_packet_v1 *packet);
int ssr_packet_handle_send(struct ssr_state *state);

#endif