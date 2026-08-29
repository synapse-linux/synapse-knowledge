// SPDX-License-Identifier: GPL-3.0-or-later
#define _POSIX_C_SOURCE 200809L

#include "knowledge_internal.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void set_error(char *error, size_t size, const char *format, ...) {
    if (!error || size == 0) return;
    va_list arguments;
    va_start(arguments, format);
    (void)vsnprintf(error, size, format, arguments);
    va_end(arguments);
}

static int64_t monotonic_ms(void) {
    struct timespec value;
    if (clock_gettime(CLOCK_MONOTONIC, &value) != 0) return -1;
    return (int64_t)value.tv_sec * 1000 + value.tv_nsec / 1000000;
}

extern char **environ;

static void terminate_child(pid_t child) {
    if (child <= 0) return;
    if (kill(-child, SIGKILL) != 0) (void)kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
}

int sk_run_capture(char *const arguments[], char **output, size_t *size_out,
                   int timeout_ms, char *error, size_t error_size) {
    if (!arguments || !arguments[0] || !output || !size_out
        || timeout_ms < 1 || timeout_ms > 30000) {
        errno = EINVAL;
        set_error(error, error_size, "invalid parser process request");
        return -1;
    }
    int descriptors[2];
    if (pipe(descriptors) != 0) {
        set_error(error, error_size, "cannot create parser output pipe");
        return -1;
    }
    if (fcntl(descriptors[0], F_SETFD, FD_CLOEXEC) != 0
        || fcntl(descriptors[1], F_SETFD, FD_CLOEXEC) != 0) {
        int saved = errno;
        close(descriptors[0]); close(descriptors[1]); errno = saved;
        set_error(error, error_size, "cannot protect parser output pipe");
        return -1;
    }
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int spawn_error = posix_spawn_file_actions_init(&actions);
    int actions_initialized = spawn_error == 0;
    if (spawn_error == 0)
        spawn_error = posix_spawn_file_actions_adddup2(&actions, descriptors[1],
                                                       STDOUT_FILENO);
    if (spawn_error == 0)
        spawn_error = posix_spawn_file_actions_addopen(&actions, STDERR_FILENO,
                                                       "/dev/null", O_WRONLY, 0);
    if (spawn_error == 0)
        spawn_error = posix_spawn_file_actions_addclose(&actions, descriptors[0]);
    if (spawn_error == 0)
        spawn_error = posix_spawn_file_actions_addclose(&actions, descriptors[1]);
    if (spawn_error == 0) spawn_error = posix_spawnattr_init(&attributes);
    int attributes_initialized = spawn_error == 0;
    if (spawn_error == 0)
        spawn_error = posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    if (spawn_error == 0) spawn_error = posix_spawnattr_setpgroup(&attributes, 0);
    pid_t child = -1;
    if (spawn_error == 0) {
        if (arguments[0][0] == '/')
            spawn_error = posix_spawn(&child, arguments[0], &actions, &attributes,
                                      arguments, environ);
        else
            spawn_error = posix_spawnp(&child, arguments[0], &actions, &attributes,
                                       arguments, environ);
    }
    if (attributes_initialized) (void)posix_spawnattr_destroy(&attributes);
    if (actions_initialized) (void)posix_spawn_file_actions_destroy(&actions);
    if (spawn_error != 0 || child <= 0) {
        close(descriptors[0]); close(descriptors[1]);
        errno = spawn_error ? spawn_error : ECHILD;
        set_error(error, error_size, "cannot start Synapse Doc");
        return -1;
    }
    close(descriptors[1]);
    int flags = fcntl(descriptors[0], F_GETFL, 0);
    if (flags >= 0) (void)fcntl(descriptors[0], F_SETFL, flags | O_NONBLOCK);

    size_t capacity = 4096U;
    char *data = malloc(capacity + 1U);
    if (!data) {
        close(descriptors[0]);
        terminate_child(child);
        return -1;
    }
    size_t used = 0;
    int eof = 0, child_done = 0, status = 0;
    int64_t started = monotonic_ms();
    for (;;) {
        if (!eof) {
            struct pollfd descriptor = {
                .fd = descriptors[0], .events = POLLIN | POLLHUP
            };
            int ready;
            do ready = poll(&descriptor, 1, 20); while (ready < 0 && errno == EINTR);
            if (ready < 0) goto fail;
            for (;;) {
                if (used == capacity) {
                    if (capacity >= SK_CHILD_OUTPUT_LIMIT) {
                        errno = EFBIG;
                        set_error(error, error_size, "Synapse Doc output exceeds 32 MiB");
                        goto fail;
                    }
                    size_t next = capacity * 2U;
                    if (next > SK_CHILD_OUTPUT_LIMIT) next = SK_CHILD_OUTPUT_LIMIT;
                    char *grown = realloc(data, next + 1U);
                    if (!grown) goto fail;
                    data = grown;
                    capacity = next;
                }
                ssize_t count = read(descriptors[0], data + used, capacity - used);
                if (count > 0) {
                    used += (size_t)count;
                    continue;
                }
                if (count == 0) eof = 1;
                else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                    goto fail;
                break;
            }
        }
        if (!child_done) {
            pid_t waited = waitpid(child, &status, WNOHANG);
            if (waited == child) child_done = 1;
            else if (waited < 0 && errno != EINTR) goto fail_no_child;
        }
        if (child_done && eof) break;
        int64_t now = monotonic_ms();
        if (started < 0 || now < 0 || now - started > timeout_ms) {
            errno = ETIMEDOUT;
            set_error(error, error_size, "Synapse Doc timed out");
            goto fail;
        }
    }
    close(descriptors[0]);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        free(data);
        set_error(error, error_size, "Synapse Doc rejected the Markdown source");
        errno = EIO;
        return -1;
    }
    data[used] = '\0';
    *output = data;
    *size_out = used;
    return 0;

fail:
    {
        int saved = errno;
        close(descriptors[0]);
        terminate_child(child);
        free(data);
        errno = saved;
        if (!error || error_size == 0 || !error[0])
            set_error(error, error_size, "cannot capture Synapse Doc output");
        return -1;
    }
fail_no_child:
    {
        int saved = errno;
        close(descriptors[0]);
        free(data);
        errno = saved;
        set_error(error, error_size, "cannot wait for Synapse Doc");
        return -1;
    }
}
