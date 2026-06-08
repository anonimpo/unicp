#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#if defined(_WIN32) || defined(_WIN64)
#define strcasecmp _stricmp
#else
#include <unistd.h>
#include <termios.h>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#endif

// Standard Base64 encoding table for SSH OSC 52 mode
const char b64chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Built-in Base64 encoder (needed for OSC 52/5522)
char *base64_encode(const unsigned char *data, size_t input_length,
                    size_t *output_length) {
  *output_length = 4 * ((input_length + 2) / 3);
  char *encoded_data = malloc(*output_length + 1);
  if (encoded_data == NULL)
    return NULL;

  for (size_t i = 0, j = 0; i < input_length;) {
    uint32_t octet_a = i < input_length ? data[i] : 0;
    i++;
    uint32_t octet_b = i < input_length ? data[i] : 0;
    i++;
    uint32_t octet_c = i < input_length ? data[i] : 0;
    i++;

    uint32_t triple = (octet_a << 0x10) + (octet_b << 0x08) + octet_c;

    encoded_data[j++] = b64chars[(triple >> 3 * 6) & 0x3F];
    encoded_data[j++] = b64chars[(triple >> 2 * 6) & 0x3F];
    encoded_data[j++] =
        (i > input_length + 1) ? '=' : b64chars[(triple >> 1 * 6) & 0x3F];
    encoded_data[j++] =
        (i > input_length) ? '=' : b64chars[(triple >> 0 * 6) & 0x3F];
  }
  encoded_data[*output_length] = '\0';
  return encoded_data;
}

typedef int (*base64_write_fn)(const char *data, size_t len, void *ctx);

typedef struct {
  unsigned char pending[3];
  size_t pending_len;
  base64_write_fn write;
  void *ctx;
} base64_stream_t;

static int base64_write_quad(base64_stream_t *stream,
                             const unsigned char input[3], size_t input_len) {
  char encoded[4];
  uint32_t triple = ((uint32_t)input[0] << 16) | ((uint32_t)input[1] << 8) |
                    (uint32_t)input[2];

  encoded[0] = b64chars[(triple >> 18) & 0x3F];
  encoded[1] = b64chars[(triple >> 12) & 0x3F];
  encoded[2] = input_len > 1 ? b64chars[(triple >> 6) & 0x3F] : '=';
  encoded[3] = input_len > 2 ? b64chars[triple & 0x3F] : '=';

  return stream->write(encoded, sizeof(encoded), stream->ctx);
}

void base64_stream_init(base64_stream_t *stream, base64_write_fn write,
                        void *ctx) {
  stream->pending_len = 0;
  stream->write = write;
  stream->ctx = ctx;
}

int base64_stream_update(base64_stream_t *stream, const unsigned char *data,
                         size_t len) {
  size_t offset = 0;

  if (stream->pending_len > 0) {
    while (stream->pending_len < 3 && offset < len) {
      stream->pending[stream->pending_len++] = data[offset++];
    }
    if (stream->pending_len == 3) {
      if (base64_write_quad(stream, stream->pending, 3) != 0)
        return 1;
      stream->pending_len = 0;
    }
  }

  while (offset + 3 <= len) {
    if (base64_write_quad(stream, data + offset, 3) != 0)
      return 1;
    offset += 3;
  }

  while (offset < len) {
    stream->pending[stream->pending_len++] = data[offset++];
  }

  return 0;
}

int base64_stream_finish(base64_stream_t *stream) {
  if (stream->pending_len == 0)
    return 0;

  unsigned char final[3] = {0, 0, 0};
  memcpy(final, stream->pending, stream->pending_len);
  if (base64_write_quad(stream, final, stream->pending_len) != 0)
    return 1;

  stream->pending_len = 0;
  return 0;
}

#ifndef _WIN32
bool find_executable_in_path(const char *name, char *resolved_path,
                             size_t path_len) {
  const char *path_env = getenv("PATH");
  if (path_env == NULL)
    return false;

  const char *start = path_env;
  while (*start) {
    const char *end = strchr(start, ':');
    size_t dir_len = end ? (size_t)(end - start) : strlen(start);
    if (dir_len > 0 && dir_len + 1 + strlen(name) < PATH_MAX) {
      char candidate[PATH_MAX];
      memcpy(candidate, start, dir_len);
      candidate[dir_len] = '/';
      strcpy(candidate + dir_len + 1, name);
      if (access(candidate, X_OK) == 0) {
        if (path_len > strlen(candidate)) {
          strcpy(resolved_path, candidate);
          return true;
        }
      }
    }
    if (!end)
      break;
    start = end + 1;
  }
  return false;
}

static int execute_command(char *const argv[]) {
  pid_t pid = fork();
  if (pid < 0)
    return 1;

  if (pid == 0) {
    execvp(argv[0], argv);
    _exit(127);
  }

  int status = 0;
  waitpid(pid, &status, 0);
  return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}

static int spawn_command_with_input(char *const argv[], const unsigned char *data,
                                    size_t len) {
  int pipefd[2];
  if (pipe(pipefd) != 0)
    return 1;

  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return 1;
  }

  if (pid == 0) {
    close(pipefd[1]);
    dup2(pipefd[0], STDIN_FILENO);
    close(pipefd[0]);
    execvp(argv[0], argv);
    _exit(127);
  }

  close(pipefd[0]);
  size_t written = 0;
  while (written < len) {
    ssize_t ret = write(pipefd[1], data + written, len - written);
    if (ret <= 0) {
      close(pipefd[1]);
      waitpid(pid, NULL, 0);
      return 1;
    }
    written += (size_t)ret;
  }
  close(pipefd[1]);

  int status = 0;
  waitpid(pid, &status, 0);
  return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}

static int spawn_command_with_input_stream(char *const argv[], FILE *file,
                                           const unsigned char *head,
                                           size_t head_len) {
  int pipefd[2];
  if (pipe(pipefd) != 0)
    return 1;

  pid_t pid = fork();
  if (pid < 0) {
    close(pipefd[0]);
    close(pipefd[1]);
    return 1;
  }

  if (pid == 0) {
    close(pipefd[1]);
    dup2(pipefd[0], STDIN_FILENO);
    close(pipefd[0]);
    execvp(argv[0], argv);
    _exit(127);
  }

  close(pipefd[0]);
  size_t written = 0;
  if (head_len > 0) {
    ssize_t ret = write(pipefd[1], head, head_len);
    if (ret <= 0) {
      close(pipefd[1]);
      waitpid(pid, NULL, 0);
      return 1;
    }
    written += (size_t)ret;
  }

  unsigned char buffer[4096];
  size_t bytes_read;
  while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    size_t offset = 0;
    while (offset < bytes_read) {
      ssize_t ret = write(pipefd[1], buffer + offset, bytes_read - offset);
      if (ret <= 0) {
        close(pipefd[1]);
        waitpid(pid, NULL, 0);
        return 1;
      }
      offset += (size_t)ret;
      written += (size_t)ret;
    }
  }

  close(pipefd[1]);
  int status = 0;
  waitpid(pid, &status, 0);
  return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : 1;
}
#endif

#if defined(__APPLE__)
static void escape_applescript_string(const char *input, char *output,
                                     size_t output_len) {
  size_t out = 0;
  for (size_t i = 0; input[i] != '\0' && out + 2 < output_len; ++i) {
    if (input[i] == '"' || input[i] == '\\') {
      output[out++] = '\\';
    }
    output[out++] = input[i];
  }
  output[out] = '\0';
}
#endif

#if defined(_WIN32) || defined(_WIN64)
static void escape_powershell_path(const char *input, char *output,
                                   size_t output_len) {
  size_t out = 0;
  for (size_t i = 0; input[i] != '\0' && out + 2 < output_len; ++i) {
    if (input[i] == '\'') {
      output[out++] = '\'';
      output[out++] = '\'';
    } else {
      output[out++] = input[i];
    }
  }
  output[out] = '\0';
}
#endif

typedef enum {
  TERM_UNKNOWN,
  TERM_KITTY,
  TERM_ITERM2,
  TERM_GHOSTTY
} terminal_type_t;

static terminal_type_t detect_terminal_type(void) {
  const char *term_program = getenv("TERM_PROGRAM");
  const char *term = getenv("TERM");
  const char *lc_terminal = getenv("LC_TERMINAL");

  if (term_program) {
    if (strstr(term_program, "iTerm") || strstr(term_program, "iTerm.app"))
      return TERM_ITERM2;
    if (strstr(term_program, "kitty"))
      return TERM_KITTY;
  }

  if (lc_terminal) {
    if (strstr(lc_terminal, "iTerm") || strstr(lc_terminal, "iTerm.app"))
      return TERM_ITERM2;
    if (strstr(lc_terminal, "kitty"))
      return TERM_KITTY;
  }

  if (term) {
    if (strstr(term, "kitty") || strstr(term, "xterm-kitty"))
      return TERM_KITTY;
    if (strstr(term, "ghost"))
      return TERM_GHOSTTY;
    if (strstr(term, "iTerm"))
      return TERM_ITERM2;
  }

  return TERM_UNKNOWN;
}

// Automatically detect if we are running inside an SSH session
bool is_ssh_session() {
  return (getenv("SSH_TTY") != NULL || getenv("SSH_CLIENT") != NULL ||
          getenv("SSH_CONNECTION") != NULL);
}

// Detect MIME type based on magic bytes and fallback to extension
const char *detect_mime_type(const unsigned char *data, size_t len,
                             const char *filename) {
  if (len >= 8 && data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E &&
      data[3] == 0x47 && data[4] == 0x0D && data[5] == 0x0A &&
      data[6] == 0x1A && data[7] == 0x0A) {
    return "image/png";
  }
  if (len >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
    return "image/jpeg";
  }
  if (len >= 4 && data[0] == 'G' && data[1] == 'I' && data[2] == 'F' &&
      data[3] == '8') {
    return "image/gif";
  }

  // Fallback to filename extension
  if (filename) {
    const char *dot = strrchr(filename, '.');
    if (dot) {
      if (strcasecmp(dot, ".png") == 0)
        return "image/png";
      if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0)
        return "image/jpeg";
      if (strcasecmp(dot, ".gif") == 0)
        return "image/gif";
    }
  }

  return "text/plain";
}

bool is_image_mime(const char *mime) {
  return (strncmp(mime, "image/", 6) == 0);
}

// Find available local clipboard command based on OS environment and MIME type
bool get_local_clipboard_cmd(bool is_img, const char *mime,
                             const char *filename, char *cmd_buf,
                             size_t buf_len, bool *self_contained,
                             char *argv[], size_t argv_len) {
  (void)filename;
  *self_contained = false;
#if defined(__APPLE__)
  if (is_img && filename) {
    char abs_path[PATH_MAX];
    if (realpath(filename, abs_path) != NULL) {
      const char *pic_type = "PNG picture";
      if (strcmp(mime, "image/jpeg") == 0) {
        pic_type = "JPEG picture";
      } else if (strcmp(mime, "image/gif") == 0) {
        pic_type = "GIF picture";
      }

      char escaped_path[PATH_MAX * 2];
      escape_applescript_string(abs_path, escaped_path, sizeof(escaped_path));
      int n = snprintf(cmd_buf, buf_len,
                       "set the clipboard to (read (POSIX file \"%s\") as %s)",
                       escaped_path, pic_type);
      if (n < 0 || (size_t)n >= buf_len)
        return false;

      *self_contained = true;
      if (argv_len > 3) {
        argv[0] = "osascript";
        argv[1] = "-e";
        argv[2] = cmd_buf;
        argv[3] = NULL;
      }
      return true;
    }
  }

  snprintf(cmd_buf, buf_len, "pbcopy");
  if (argv_len > 1) {
    argv[0] = "pbcopy";
    argv[1] = NULL;
  }
  return true;
#elif defined(_WIN32) || defined(_WIN64)
  if (is_img && filename) {
    char abs_path[PATH_MAX];
    if (realpath(filename, abs_path) != NULL) {
      for (int i = 0; abs_path[i]; i++) {
        if (abs_path[i] == '\\')
          abs_path[i] = '/';
      }

      char escaped_path[PATH_MAX * 2];
      escape_powershell_path(abs_path, escaped_path, sizeof(escaped_path));
      int n = snprintf(
          cmd_buf, buf_len,
          "Add-Type -AssemblyName System.Windows.Forms; "
          "[System.Windows.Forms.Clipboard]::SetImage([System.Drawing.Image]::FromFile('%s'))",
          escaped_path);
      if (n < 0 || (size_t)n >= buf_len)
        return false;

      *self_contained = true;
      if (argv_len > 4) {
        argv[0] = "powershell";
        argv[1] = "-NoProfile";
        argv[2] = "-Command";
        argv[3] = cmd_buf;
        argv[4] = NULL;
      }
      return true;
    }
  }

  snprintf(cmd_buf, buf_len, "clip");
  if (argv_len > 1) {
    argv[0] = "clip";
    argv[1] = NULL;
  }
  return true;
#else
  bool has_wl = (getenv("WAYLAND_DISPLAY") != NULL);
  char resolved[PATH_MAX];
  if (has_wl && find_executable_in_path("wl-copy", resolved, sizeof(resolved))) {
    if (snprintf(cmd_buf, buf_len, "%s", resolved) < 0)
      return false;
    if (is_img) {
      size_t used = strlen(cmd_buf) + 1;
      if (used >= buf_len || snprintf(cmd_buf + used, buf_len - used, "%s", mime) < 0)
        return false;
      if (argv_len > 3) {
        argv[0] = cmd_buf;
        argv[1] = "-t";
        argv[2] = cmd_buf + used;
        argv[3] = NULL;
      }
    } else if (argv_len > 1) {
      argv[0] = cmd_buf;
      argv[1] = NULL;
    }
    return true;
  } else if (find_executable_in_path("xclip", resolved, sizeof(resolved))) {
    if (snprintf(cmd_buf, buf_len, "%s", resolved) < 0)
      return false;
    if (is_img) {
      size_t used = strlen(cmd_buf) + 1;
      if (used >= buf_len || snprintf(cmd_buf + used, buf_len - used, "%s", mime) < 0)
        return false;
      if (argv_len > 5) {
        argv[0] = cmd_buf;
        argv[1] = "-selection";
        argv[2] = "clipboard";
        argv[3] = "-t";
        argv[4] = cmd_buf + used;
        argv[5] = NULL;
      }
    } else if (argv_len > 4) {
      argv[0] = cmd_buf;
      argv[1] = "-selection";
      argv[2] = "clipboard";
      argv[3] = NULL;
    }
    return true;
  } else if (find_executable_in_path("xsel", resolved, sizeof(resolved))) {
    if (snprintf(cmd_buf, buf_len, "%s", resolved) < 0)
      return false;
    if (is_img) {
      size_t used = strlen(cmd_buf) + 1;
      if (used >= buf_len || snprintf(cmd_buf + used, buf_len - used, "%s", mime) < 0)
        return false;
      if (argv_len > 6) {
        argv[0] = cmd_buf;
        argv[1] = "--clipboard";
        argv[2] = "--input";
        argv[3] = "--mime-type";
        argv[4] = cmd_buf + used;
        argv[5] = NULL;
      }
    } else if (argv_len > 4) {
      argv[0] = cmd_buf;
      argv[1] = "--clipboard";
      argv[2] = "--input";
      argv[3] = NULL;
    }
    return true;
  }
  return false;
#endif
}

#ifndef _WIN32
// Consume the OSC 5522 response from terminal to prevent it from leaking into shell stdin
void consume_osc_reply(int timeout_ms) {
  if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
    return;
  }

  struct termios oldt, newt;
  if (tcgetattr(STDIN_FILENO, &oldt) != 0) {
    return;
  }

  newt = oldt;
  newt.c_lflag &= ~(ICANON | ECHO);
  newt.c_cc[VMIN] = 1;
  newt.c_cc[VTIME] = 0;

  if (tcsetattr(STDIN_FILENO, TCSANOW, &newt) != 0) {
    return;
  }

  struct pollfd pfd;
  pfd.fd = STDIN_FILENO;
  pfd.events = POLLIN;

  char buf[256];
  int buf_idx = 0;

  while (buf_idx < (int)sizeof(buf) - 1) {
    int ret = poll(&pfd, 1, timeout_ms);
    if (ret <= 0) {
      break;
    }

    char c;
    if (read(STDIN_FILENO, &c, 1) != 1) {
      break;
    }

    buf[buf_idx++] = c;
    buf[buf_idx] = '\0';

    if (c == '\x07') {
      break;
    } else if (c == '\\' && buf_idx >= 2 && buf[buf_idx - 2] == '\x1b') {
      break;
    }

    if (buf_idx >= 6) {
      if (buf[0] != '\x1b' || buf[1] != ']' || buf[2] != '5' ||
          buf[3] != '5' || buf[4] != '2' || buf[5] != '2') {
        break;
      }
    }
  }

  tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
}
#endif

static int stdout_base64_write(const char *data, size_t len, void *ctx) {
  (void)ctx;
  return fwrite(data, 1, len, stdout) == len ? 0 : 1;
}
static int nested_base64_write(const char *data, size_t len, void *ctx) {
  return base64_stream_update((base64_stream_t *)ctx,
                              (const unsigned char *)data, len);
}

static int send_ssh_text_stream(FILE *file, const unsigned char *head,
                                size_t head_len) {
  base64_stream_t stream;
  unsigned char buffer[4096];
  size_t bytes_read;

  printf("\033]52;c;");
  base64_stream_init(&stream, stdout_base64_write, NULL);

  if (head_len > 0 && base64_stream_update(&stream, head, head_len) != 0)
    return 1;

  while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    if (base64_stream_update(&stream, buffer, bytes_read) != 0)
      return 1;
  }

  if (base64_stream_finish(&stream) != 0)
    return 1;

  printf("\a");
  fflush(stdout);
  return 0;
}

static int send_ssh_data_uri_stream(FILE *file, const char *mime,
                                    const unsigned char *head,
                                    size_t head_len) {
  base64_stream_t outer;
  base64_stream_t inner;
  unsigned char buffer[4096];
  size_t bytes_read;
  char prefix[128];
  int prefix_len = snprintf(prefix, sizeof(prefix), "data:%s;base64,", mime);
  if (prefix_len < 0 || (size_t)prefix_len >= sizeof(prefix))
    return 1;

  printf("\033]52;c;");
  base64_stream_init(&outer, stdout_base64_write, NULL);
  base64_stream_init(&inner, nested_base64_write, &outer);

  if (base64_stream_update(&outer, (const unsigned char *)prefix,
                           (size_t)prefix_len) != 0)
    return 1;

  if (head_len > 0 && base64_stream_update(&inner, head, head_len) != 0)
    return 1;

  while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    if (base64_stream_update(&inner, buffer, bytes_read) != 0)
      return 1;
  }

  if (base64_stream_finish(&inner) != 0)
    return 1;

  if (base64_stream_finish(&outer) != 0)
    return 1;

  printf("\a");
  fflush(stdout);
  return 0;
}

static int send_ssh_image_stream(FILE *file, const char *mime,
                                 const unsigned char *head, size_t head_len) {
  terminal_type_t terminal = detect_terminal_type();
  if (terminal == TERM_ITERM2) {
    (void)file;
    (void)mime;
    (void)head;
    (void)head_len;
    fprintf(stderr,
            "Error: iTerm2 cannot copy images through SSH; use --as-data-uri "
            "or a terminal with OSC 5522 support.\n");
    return 1;
  }

  printf("\033]5522;type=write\a");
  fflush(stdout);

  size_t mime_b64_len;
  char *mime_b64 = base64_encode((const unsigned char *)mime, strlen(mime),
                                 &mime_b64_len);
  if (!mime_b64)
    return 1;

  unsigned char buffer[4096];
  size_t bytes_read;

  if (head_len > 0) {
    size_t encoded_len;
    char *encoded = base64_encode(head, head_len, &encoded_len);
    if (!encoded) {
      free(mime_b64);
      return 1;
    }
    printf("\033]5522;type=wdata:mime=%s;%s\a", mime_b64, encoded);
    fflush(stdout);
    free(encoded);
  }

  while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
    size_t encoded_len;
    char *encoded = base64_encode(buffer, bytes_read, &encoded_len);
    if (!encoded) {
      free(mime_b64);
      return 1;
    }
    printf("\033]5522;type=wdata:mime=%s;%s\a", mime_b64, encoded);
    fflush(stdout);
    free(encoded);
  }

  free(mime_b64);
  printf("\033]5522;type=wdata\a");
  fflush(stdout);
#ifndef _WIN32
  consume_osc_reply(500);
#endif
  return 0;
}

// Send raw data to clipboard (handles both SSH and Local modes, and image
// formats)
int send_to_clipboard(const unsigned char *data, size_t len,
                      const char *filename) {
  const char *mime = detect_mime_type(data, len, filename);
  bool is_img = is_image_mime(mime);

  if (is_ssh_session()) {
    if (is_img) {
      // --- SSH MODE: OSC 5522 Terminal Sequence for Images (Kitty Clipboard
      // Protocol) ---

      // 1. Initiation
      printf("\033]5522;type=write\a");
      fflush(stdout);

      // 2. Base64-encode MIME type
      size_t mime_b64_len;
      char *mime_b64 = base64_encode((const unsigned char *)mime, strlen(mime),
                                     &mime_b64_len);
      if (!mime_b64)
        return 1;

      // 3. Send in chunks (max 4096 bytes pre-encoding)
      const size_t max_chunk_size = 4096;
      for (size_t offset = 0; offset < len; offset += max_chunk_size) {
        size_t chunk_size = len - offset;
        if (chunk_size > max_chunk_size) {
          chunk_size = max_chunk_size;
        }

        size_t encoded_chunk_len;
        char *encoded_chunk =
            base64_encode(data + offset, chunk_size, &encoded_chunk_len);
        if (!encoded_chunk) {
          free(mime_b64);
          return 1;
        }

        printf("\033]5522;type=wdata:mime=%s;%s\a", mime_b64, encoded_chunk);
        fflush(stdout);
        free(encoded_chunk);
      }

      free(mime_b64);

      // 4. Termination
      printf("\033]5522;type=wdata\a");
      fflush(stdout);
#ifndef _WIN32
      consume_osc_reply(500);
#endif
      return 0;
    } else {
      // --- SSH MODE: Standard OSC 52 for Text ---
      size_t out_len;
      char *b64_str = base64_encode(data, len, &out_len);
      if (!b64_str)
        return 1;

      printf("\033]52;c;%s\a", b64_str);
      fflush(stdout);
      free(b64_str);
      return 0;
    }
  } else {
    // --- LOCAL MODE: OS Native Clipboard ---
    char cmd[PATH_MAX * 2];
    bool self_contained = false;
    char *argv[16] = {0};
    if (!get_local_clipboard_cmd(is_img, mime, filename, cmd, sizeof(cmd),
                                 &self_contained, argv, sizeof(argv) /
                                                           sizeof(argv[0]))) {
      fprintf(stderr, "Error: No local clipboard utility found (install xclip, "
                      "xsel, or wl-copy).\n");
      return 1;
    }

    if (self_contained) {
#ifndef _WIN32
      return execute_command(argv);
#else
      int ret = system(cmd);
      return (ret == 0) ? 0 : 1;
#endif
    } else {
#ifndef _WIN32
      return spawn_command_with_input(argv, data, len);
#else
      FILE *pipe = popen(cmd, "w");
      if (!pipe) {
        fprintf(stderr, "Error: Failed to open clipboard pipe.\n");
        return 1;
      }

      fwrite(data, 1, len, pipe);
      int status = pclose(pipe);
      return (status == 0) ? 0 : 1;
#endif
    }
  }
}

// Copy file contents
int copy_file_contents(const char *filename, bool as_data_uri) {
  FILE *file = fopen(filename, "rb");
  if (!file) {
    fprintf(stderr, "Error: File '%s' not found.\n", filename);
    return 1;
  }

  unsigned char head[16];
  size_t head_len = fread(head, 1, sizeof(head), file);
  if (head_len == 0 && ferror(file)) {
    fprintf(stderr, "Error: Failed to read '%s'.\n", filename);
    fclose(file);
    return 1;
  }

  const char *mime = detect_mime_type(head, head_len, filename);
  bool is_img = is_image_mime(mime);

#ifndef SUPPORT_IMAGE
  if (is_img) {
    fprintf(stderr, "Error: Image support not compiled in this build of unicp.\n");
    fclose(file);
    return 1;
  }
#endif

  if (!is_ssh_session()) {
    char cmd[PATH_MAX * 2];
    bool self_contained = false;
    char *argv[16] = {0};
    if (!get_local_clipboard_cmd(is_img, mime, filename, cmd, sizeof(cmd),
                                 &self_contained, argv,
                                 sizeof(argv) / sizeof(argv[0]))) {
      fprintf(stderr, "Error: No local clipboard utility found (install xclip, "
                      "xsel, or wl-copy).\n");
      fclose(file);
      return 1;
    }

    if (self_contained) {
      fclose(file);
#ifndef _WIN32
      return execute_command(argv);
#else
      int ret = system(cmd);
      return (ret == 0) ? 0 : 1;
#endif
    }

    int result = 1;
#ifndef _WIN32
    result = spawn_command_with_input_stream(argv, file, head, head_len);
#else
    FILE *pipe = popen(cmd, "w");
    if (!pipe) {
      fprintf(stderr, "Error: Failed to open clipboard pipe.\n");
      fclose(file);
      return 1;
    }

    if (head_len > 0) {
      fwrite(head, 1, head_len, pipe);
    }
    unsigned char buffer[4096];
    size_t bytes_read;
    while ((bytes_read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
      fwrite(buffer, 1, bytes_read, pipe);
    }
    int status = pclose(pipe);
    fclose(file);
    result = (status == 0) ? 0 : 1;
#endif
    if (result == 0) {
      printf("Contents of '%s' copied to clipboard!\n", filename);
    }
    return result;
  }

  int result;
  if (as_data_uri) {
    result = send_ssh_data_uri_stream(file, mime, head, head_len);
  } else if (is_img) {
    result = send_ssh_image_stream(file, mime, head, head_len);
  } else {
    result = send_ssh_text_stream(file, head, head_len);
  }

  fclose(file);
  if (result == 0) {
    printf("Contents of '%s' copied to clipboard!\n", filename);
  }
  return result;
}

// Copy absolute path
int copy_absolute_path(const char *target) {
  char abs_path[PATH_MAX];

  if (realpath(target, abs_path) == NULL) {
    fprintf(stderr, "Error: Target '%s' does not exist.\n", target);
    return 1;
  }

  int result =
      send_to_clipboard((unsigned char *)abs_path, strlen(abs_path), NULL);
  if (result == 0) {
    printf("Path '%s' copied to clipboard!\n", abs_path);
  }
  return result;
}

void print_version(void) {
  printf("unicp version 1.1.0-develop\n");
  printf("Features:\n");
  printf("  [+] text      (OSC 52 and local plain text clipboard)\n");
#ifdef SUPPORT_IMAGE
  printf("  [+] image     (OSC 5522 and local rich/image clipboard)\n");
#else
  printf("  [-] image     (Disabled - Image support not compiled)\n");
#endif
}

void print_usage(const char *prog_name) {
#ifdef SUPPORT_IMAGE
  fprintf(stderr, "Universal Clipboard Utility (SSH & Local)\n");
#else
  fprintf(stderr, "Universal Clipboard Utility (SSH & Local - Text-Only Build)\n");
#endif
  fprintf(stderr, "Usage:\n");
#ifdef SUPPORT_IMAGE
  fprintf(stderr, "  %s -f <filename>  (Copy file contents/images)\n",
          prog_name);
  fprintf(stderr,
          "  %s --as-data-uri -f <filename>  (Copy as data URI via OSC 52)\n",
          prog_name);
#else
  fprintf(stderr, "  %s -f <filename>  (Copy text file contents)\n",
          prog_name);
  fprintf(stderr,
          "  %s --as-data-uri -f <filename>  (Copy as data URI via OSC 52)\n",
          prog_name);
#endif
  fprintf(stderr, "  %s -p [target]    (Copy absolute path, defaults to '.')\n",
          prog_name);
  fprintf(stderr, "  %s -h, --help     (Show this text)\n", prog_name);
  fprintf(stderr, "  %s -v, --version  (Show version and features)\n", prog_name);
  fprintf(stderr, "\n \033[33m!WARNING This is a Personal Project\033[0m\n");
}

#ifndef TEST
int main(int argc, char *argv[]) {
#ifndef _WIN32
  signal(SIGPIPE, SIG_IGN);
#endif

  if (argc < 2) {
    print_usage(argv[0]);
    return 1;
  }

  bool as_data_uri = false;
  const char *filename = NULL;
  const char *target = NULL;

  for (int i = 1; i < argc; ++i) {
    if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      print_usage(argv[0]);
      return 0;
    }
    if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
      print_version();
      return 0;
    }
    if (strcmp(argv[i], "--as-data-uri") == 0) {
      as_data_uri = true;
      continue;
    }
    if (strcmp(argv[i], "-f") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "Usage: %s -f <filename>\n", argv[0]);
        return 1;
      }
      filename = argv[++i];
      continue;
    }
    if (strcmp(argv[i], "-p") == 0) {
      if (i + 1 < argc) {
        target = argv[++i];
      } else {
        target = ".";
      }
      continue;
    }
    if (argv[i][0] == '-') {
      fprintf(stderr, "Unknown option: %s\n", argv[i]);
      print_usage(argv[0]);
      return 1;
    }
  }

  if (filename) {
    return copy_file_contents(filename, as_data_uri);
  }

  if (target) {
    return copy_absolute_path(target);
  }

  print_usage(argv[0]);
  return 1;
}
#endif
