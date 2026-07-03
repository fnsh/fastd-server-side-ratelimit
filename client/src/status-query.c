#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	int fd;
	struct sockaddr_un addr;
	char buf[1024];

	if (argc != 2) {
		fprintf(stderr, "Usage: %s <socket-path>\n", argv[0]);
		return 1;
	}

	if (strlen(argv[1]) >= sizeof(addr.sun_path)) {
		fprintf(stderr, "Socket path too long: %s\n", argv[1]);
		return 1;
	}

	fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) {
		perror("socket");
		return 1;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strncpy(addr.sun_path, argv[1], sizeof(addr.sun_path) - 1);

	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		perror("connect");
		close(fd);
		return 1;
	}

	while (1) {
		ssize_t nread = recv(fd, buf, sizeof(buf), 0);
		if (nread == 0) {
			break;
		}
		if (nread < 0) {
			if (errno == EINTR) {
				continue;
			}
			perror("recv");
			close(fd);
			return 1;
		}

		for (ssize_t offset = 0; offset < nread;) {
			ssize_t nwritten = write(STDOUT_FILENO, buf + offset, (size_t)(nread - offset));
			if (nwritten < 0) {
				if (errno == EINTR) {
					continue;
				}
				perror("write");
				close(fd);
				return 1;
			}
			offset += nwritten;
		}
	}

	if (close(fd) < 0) {
		perror("close");
		return 1;
	}

	return 0;
}
