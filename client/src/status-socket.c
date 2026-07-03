#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "log.h"
#include "server-side-ratelimit.h"

static int ssr_status_socket_write_json(struct ssr_state *state, int client_fd)
{
	uint32_t remote_flags = ntohl(state->last_server_packet.global_configuration_flags);
	uint32_t remote_downstream_target = ntohl(state->last_server_packet.downstream_target);
	uint32_t remote_upstream_target = ntohl(state->last_server_packet.upstream_target);
	uint32_t remote_downstream_configured = ntohl(state->last_server_packet.downstream_configured);
	uint32_t remote_upstream_configured = ntohl(state->last_server_packet.upstream_configured);
	uint32_t remote_downstream_min = ntohl(state->last_server_packet.downstream_min);
	uint32_t remote_downstream_max = ntohl(state->last_server_packet.downstream_max);
	uint32_t remote_upstream_min = ntohl(state->last_server_packet.upstream_min);
	uint32_t remote_upstream_max = ntohl(state->last_server_packet.upstream_max);
	struct json_object *root = NULL;
	struct json_object *communication = NULL;
	struct json_object *local = NULL;
	struct json_object *remote = NULL;
	struct json_object *local_downstream = NULL;
	struct json_object *local_upstream = NULL;
	struct json_object *remote_downstream = NULL;
	struct json_object *remote_upstream = NULL;
	const char *json;
	size_t len;
	ssize_t written;

	root = json_object_new_object();
	communication = json_object_new_object();
	local = json_object_new_object();
	remote = json_object_new_object();
	local_downstream = json_object_new_object();
	local_upstream = json_object_new_object();
	remote_downstream = json_object_new_object();
	remote_upstream = json_object_new_object();
	if (root == NULL || communication == NULL || local == NULL || remote == NULL ||
	    local_downstream == NULL || local_upstream == NULL ||
	    remote_downstream == NULL || remote_upstream == NULL) {
		ssr_log(LOG_ERR, "Failed to allocate status socket JSON object");
		if (root != NULL) {
			json_object_put(root);
		}
		if (communication != NULL) {
			json_object_put(communication);
		}
		if (local != NULL) {
			json_object_put(local);
		}
		if (remote != NULL) {
			json_object_put(remote);
		}
		if (local_downstream != NULL) {
			json_object_put(local_downstream);
		}
		if (local_upstream != NULL) {
			json_object_put(local_upstream);
		}
		if (remote_downstream != NULL) {
			json_object_put(remote_downstream);
		}
		if (remote_upstream != NULL) {
			json_object_put(remote_upstream);
		}
		return -1;
	}

	json_object_object_add(communication, "ok", json_object_new_boolean(state->communication_ok));
	json_object_object_add(communication, "last_send_time", json_object_new_int64((int64_t)state->communication_last_send_time));

	json_object_object_add(local_downstream, "target", json_object_new_int((int32_t)state->downstream_target));
	json_object_object_add(local_downstream, "configured", json_object_new_int((int32_t)state->downstream_configured));
	json_object_object_add(local_downstream, "min", json_object_new_int((int32_t)state->config.downstream_min));
	json_object_object_add(local_downstream, "max", json_object_new_int((int32_t)state->config.downstream_max));
	json_object_object_add(local_downstream, "shaping_disabled", json_object_new_boolean(state->configured.downstream_shaping_disabled));

	json_object_object_add(local_upstream, "target", json_object_new_int((int32_t)state->upstream_target));
	json_object_object_add(local_upstream, "configured", json_object_new_int((int32_t)state->upstream_configured));
	json_object_object_add(local_upstream, "min", json_object_new_int((int32_t)state->config.upstream_min));
	json_object_object_add(local_upstream, "max", json_object_new_int((int32_t)state->config.upstream_max));
	json_object_object_add(local_upstream, "shaping_disabled", json_object_new_boolean(state->configured.upstream_shaping_disabled));

	json_object_object_add(remote_downstream, "target", json_object_new_int((int32_t)remote_downstream_target));
	json_object_object_add(remote_downstream, "configured", json_object_new_int((int32_t)remote_downstream_configured));
	json_object_object_add(remote_downstream, "min", json_object_new_int((int32_t)remote_downstream_min));
	json_object_object_add(remote_downstream, "max", json_object_new_int((int32_t)remote_downstream_max));
	json_object_object_add(remote_downstream, "shaping_disabled", json_object_new_boolean((remote_flags & SSR_GCF_SERVER_DISABLE_DOWNSTREAM_SHAPING) != 0));

	json_object_object_add(remote_upstream, "target", json_object_new_int((int32_t)remote_upstream_target));
	json_object_object_add(remote_upstream, "configured", json_object_new_int((int32_t)remote_upstream_configured));
	json_object_object_add(remote_upstream, "min", json_object_new_int((int32_t)remote_upstream_min));
	json_object_object_add(remote_upstream, "max", json_object_new_int((int32_t)remote_upstream_max));
	json_object_object_add(remote_upstream, "shaping_disabled", json_object_new_boolean((remote_flags & SSR_GCF_SERVER_DISABLE_UPSTREAM_SHAPING) != 0));

	json_object_object_add(local, "downstream", local_downstream);
	json_object_object_add(local, "upstream", local_upstream);
	json_object_object_add(remote, "downstream", remote_downstream);
	json_object_object_add(remote, "upstream", remote_upstream);

	json_object_object_add(root, "communication", communication);
	json_object_object_add(root, "local", local);
	json_object_object_add(root, "remote", remote);

	json = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PRETTY);
	len = strlen(json);
	written = send(client_fd, json, len, 0);
	json_object_put(root);
	if (written < 0) {
		ssr_log_errno(LOG_ERR, errno, "status socket send");
		return -1;
	}

	if ((size_t)written != len) {
		ssr_log(LOG_ERR, "Short write on status socket: %ld of %zu bytes", written, len);
		return -1;
	}

	return 0;
}

int ssr_status_socket_init(struct ssr_state *state)
{
	struct sockaddr_un addr;
	int fd;
	int flags;

	if (state->config.status_socket_path == NULL) {
		return 0;
	}

	if (strlen(state->config.status_socket_path) >= sizeof(addr.sun_path)) {
		ssr_log(LOG_ERR, "Status socket path too long: %s", state->config.status_socket_path);
		return -1;
	}

	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) {
		ssr_log_errno(LOG_ERR, errno, "status socket");
		return -1;
	}

	flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		ssr_log_errno(LOG_ERR, errno, "status socket fcntl");
		close(fd);
		return -1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, state->config.status_socket_path, sizeof(addr.sun_path) - 1);

	if (unlink(state->config.status_socket_path) < 0 && errno != ENOENT) {
		ssr_log_errno(LOG_ERR, errno, "status socket unlink");
		close(fd);
		return -1;
	}

	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		ssr_log_errno(LOG_ERR, errno, "status socket bind");
		close(fd);
		return -1;
	}

	if (listen(fd, 4) < 0) {
		ssr_log_errno(LOG_ERR, errno, "status socket listen");
		close(fd);
		return -1;
	}

	state->status_socket = fd;
	ssr_log(LOG_INFO, "Status socket listening on %s", state->config.status_socket_path);
	return 0;
}

int ssr_status_socket_handle_query(struct ssr_state *state)
{
	int client_fd;

	if (state->status_socket < 0) {
		return 0;
	}

	while (1) {
		client_fd = accept(state->status_socket, NULL, NULL);
		if (client_fd < 0) {
			if (errno == EAGAIN || errno == EWOULDBLOCK) {
				break;
			}
			ssr_log_errno(LOG_ERR, errno, "status socket accept");
			return -1;
		}

		ssr_status_socket_write_json(state, client_fd);
		close(client_fd);
	}

	return 0;
}

int ssr_status_socket_close(struct ssr_state *state)
{
	if (state->status_socket >= 0) {
		close(state->status_socket);
		state->status_socket = -1;
	}

	if (state->config.status_socket_path != NULL) {
		if (unlink(state->config.status_socket_path) < 0 && errno != ENOENT) {
			ssr_log_errno(LOG_ERR, errno, "status socket cleanup unlink");
		}
	}

	return 0;
}
