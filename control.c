#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "bitmaskros.h"

#define MAX_FORCE 8191
#define MIN_FORCE 1638
#define FORCE_STEP 1638
#define FORCE_TIMEOUT_MS 600

static volatile sig_atomic_t running = 1;

static void handle_signal(int)
{
	running = 0;
}

static long long current_time_ms()
{
	struct timespec now;
	if (clock_gettime(CLOCK_MONOTONIC, &now) == -1) {
		perror("clock_gettime");
		exit(1);
	}
	return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int set_force(int fd, struct ff_effect *effect, int force)
{
	effect->u.constant.level = force;
	if (ioctl(fd, EVIOCSFF, effect) == -1) {
		perror("Update force feedback effect");
		return -1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *device_file_name = "/dev/input/event0";
	unsigned char ff_features[1 + FF_MAX / 8];
	struct ff_effect effect;
	struct input_event event;
	struct termios original_terminal, raw_terminal;
	int fd = -1;
	int terminal_changed = 0;
	int effect_uploaded = 0;
	int effect_started = 0;
	int force_strength = FORCE_STEP * 2;
	int steering_direction = 0;
	int sequence_state = 0;
	long long last_steering_input = 0;
	int result = 1;

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "--help") == 0)) {
		printf("Usage: %s [/dev/input/eventXX]\n", argv[0]);
		printf("Use left/right arrows to turn the wheel; up/down to adjust force.\n");
		printf("Press q or Ctrl-C to quit.\n");
		return argc > 2 ? 1 : 0;
	}
	if (argc == 2)
		device_file_name = argv[1];

	if (!isatty(STDIN_FILENO)) {
		fprintf(stderr, "Run this program in a terminal to use the arrow keys.\n");
		return 1;
	}
	if (tcgetattr(STDIN_FILENO, &original_terminal) == -1) {
		perror("Read terminal settings");
		return 1;
	}

	fd = open(device_file_name, O_RDWR);
	if (fd == -1) {
		perror("Open force feedback device");
		goto cleanup;
	}

	memset(ff_features, 0, sizeof(ff_features));
	if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff_features)), ff_features) == -1) {
		perror("Query force feedback features");
		goto cleanup;
	}
	if (!testBit(FF_CONSTANT, ff_features)) {
		fprintf(stderr, "Device does not support constant force feedback.\n");
		goto cleanup;
	}

	memset(&effect, 0, sizeof(effect));
	effect.type = FF_CONSTANT;
	effect.id = -1;
	effect.direction = 0xC000;
	effect.u.constant.level = 0;
	effect.replay.length = 0xFFFF;
	if (ioctl(fd, EVIOCSFF, &effect) == -1) {
		perror("Upload force feedback effect");
		goto cleanup;
	}
	effect_uploaded = 1;

	memset(&event, 0, sizeof(event));
	event.type = EV_FF;
	event.code = effect.id;
	event.value = 1;
	if (write(fd, &event, sizeof(event)) != sizeof(event)) {
		perror("Start force feedback effect");
		goto cleanup;
	}
	effect_started = 1;

	raw_terminal = original_terminal;
	raw_terminal.c_lflag &= ~(ICANON | ECHO);
	raw_terminal.c_cc[VMIN] = 0;
	raw_terminal.c_cc[VTIME] = 0;
	if (tcsetattr(STDIN_FILENO, TCSANOW, &raw_terminal) == -1) {
		perror("Set terminal mode");
		goto cleanup;
	}
	terminal_changed = 1;

	signal(SIGINT, handle_signal);
	signal(SIGTERM, handle_signal);

	printf("Arrow keys: left/right steer, up/down adjust force (5-25%%). q to quit.\n");
	printf("Force: 10%%\n");
	fflush(stdout);
	result = 0;

	while (running) {
		fd_set read_fds;
		struct timeval timeout;
		int ready;

		FD_ZERO(&read_fds);
		FD_SET(STDIN_FILENO, &read_fds);
		timeout.tv_sec = 0;
		timeout.tv_usec = 50000;

		ready = select(STDIN_FILENO + 1, &read_fds, NULL, NULL, &timeout);
		if (ready == -1) {
			if (errno == EINTR)
				continue;
			perror("Wait for arrow key");
			result = 1;
			break;
		}

		if (ready > 0 && FD_ISSET(STDIN_FILENO, &read_fds)) {
			unsigned char input[32];
			ssize_t bytes_read = read(STDIN_FILENO, input, sizeof(input));
			if (bytes_read == -1) {
				if (errno == EINTR || errno == EAGAIN)
					continue;
				perror("Read arrow key");
				result = 1;
				break;
			}

			for (ssize_t i = 0; i < bytes_read; ++i) {
				int arrow = 0;
				if (input[i] == 'q' || input[i] == 'Q') {
					running = 0;
					break;
				}

				if (sequence_state == 0) {
					if (input[i] == 0x1b)
						sequence_state = 1;
				} else if (sequence_state == 1) {
					sequence_state = input[i] == '[' ? 2 : 0;
				} else {
					switch (input[i]) {
					case 'A': arrow = 1; break;
					case 'B': arrow = 2; break;
					case 'C': arrow = 3; break;
					case 'D': arrow = 4; break;
					default: break;
					}
					sequence_state = 0;
				}

				if (arrow == 1 && force_strength < MAX_FORCE) {
					force_strength += FORCE_STEP;
					if (force_strength > MAX_FORCE)
						force_strength = MAX_FORCE;
				} else if (arrow == 2 && force_strength > MIN_FORCE) {
					force_strength -= FORCE_STEP;
					if (force_strength < MIN_FORCE)
						force_strength = MIN_FORCE;
				} else if (arrow == 3 || arrow == 4) {
					steering_direction = arrow == 3 ? 1 : -1;
					last_steering_input = current_time_ms();
				}

				if (arrow != 0) {
					int force = steering_direction * force_strength;
					if (set_force(fd, &effect, force) == -1) {
						result = 1;
						running = 0;
						break;
					}
					printf("\rForce: %d%%  ",
					       (force_strength * 100 + 16383) / 32767);
					fflush(stdout);
				}
			}
		}

		if (steering_direction != 0 &&
		    current_time_ms() - last_steering_input >= FORCE_TIMEOUT_MS) {
			steering_direction = 0;
			if (set_force(fd, &effect, 0) == -1) {
				result = 1;
				break;
			}
		}
	}

cleanup:
	if (terminal_changed && tcsetattr(STDIN_FILENO, TCSANOW, &original_terminal) == -1) {
		perror("Restore terminal settings");
		result = 1;
	}
	if (fd != -1) {
		if (effect_started) {
			memset(&event, 0, sizeof(event));
			event.type = EV_FF;
			event.code = effect.id;
			event.value = 0;
			if (write(fd, &event, sizeof(event)) != sizeof(event)) {
				perror("Stop force feedback effect");
				result = 1;
			}
		}
		if (effect_uploaded && ioctl(fd, EVIOCRMFF, effect.id) == -1) {
			perror("Remove force feedback effect");
			result = 1;
		}
		if (close(fd) == -1) {
			perror("Close force feedback device");
			result = 1;
		}
	}
	if (terminal_changed)
		printf("\n");
	return result;
}
