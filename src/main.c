#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) || defined(_WIN64)
#define strcasecmp _stricmp
#else
#include <unistd.h>
#include <termios.h>
#include <poll.h>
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

// Automatically detect if we are running inside an SSH session
bool is_ssh_session() {
  return (getenv("SSH_TTY") != NULL || getenv("SSH_CLIENT") != NULL);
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
                             size_t buf_len, bool *self_contained) {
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
      snprintf(cmd_buf, buf_len,
               "osascript -e \"set the clipboard to (read (POSIX file "
               "\\\"%s\\\") as %s)\"",
               abs_path, pic_type);
      *self_contained = true;
      return true;
    }
  }
  snprintf(cmd_buf, buf_len, "pbcopy");
  return true;
#elif defined(_WIN32) || defined(_WIN64)
  if (is_img && filename) {
    char abs_path[PATH_MAX];
    if (realpath(filename, abs_path) != NULL) {
      // Replace backslashes with forward slashes for PowerShell script string
      // compatibility
      for (int i = 0; abs_path[i]; i++) {
        if (abs_path[i] == '\\')
          abs_path[i] = '/';
      }
      snprintf(cmd_buf, buf_len,
               "powershell -NoProfile -Command \"Add-Type -AssemblyName "
               "System.Windows.Forms; "
               "[System.Windows.Forms.Clipboard]::SetImage([System.Drawing."
               "Image]::FromFile('%s'))\"",
               abs_path);
      *self_contained = true;
      return true;
    }
  }
  snprintf(cmd_buf, buf_len, "clip");
  return true;
#else
  // Linux/BSD: Check for wayland or X11 tools
  bool has_wl = (getenv("WAYLAND_DISPLAY") != NULL);
  if (has_wl && system("which wl-copy > /dev/null 2>&1") == 0) {
    if (is_img) {
      snprintf(cmd_buf, buf_len, "wl-copy -t %s", mime);
    } else {
      snprintf(cmd_buf, buf_len, "wl-copy");
    }
    return true;
  } else if (system("which xclip > /dev/null 2>&1") == 0) {
    if (is_img) {
      snprintf(cmd_buf, buf_len, "xclip -selection clipboard -t %s", mime);
    } else {
      snprintf(cmd_buf, buf_len, "xclip -selection clipboard");
    }
    return true;
  } else if (system("which xsel > /dev/null 2>&1") == 0) {
    if (is_img) {
      snprintf(cmd_buf, buf_len, "xsel --clipboard --input --mime-type %s",
               mime);
    } else {
      snprintf(cmd_buf, buf_len, "xsel --clipboard --input");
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
    if (!get_local_clipboard_cmd(is_img, mime, filename, cmd, sizeof(cmd),
                                 &self_contained)) {
      fprintf(stderr, "Error: No local clipboard utility found (install xclip, "
                      "xsel, or wl-copy).\n");
      return 1;
    }

    if (self_contained) {
      int ret = system(cmd);
      return (ret == 0) ? 0 : 1;
    } else {
      FILE *pipe = popen(cmd, "w");
      if (!pipe) {
        fprintf(stderr, "Error: Failed to open clipboard pipe.\n");
        return 1;
      }

      fwrite(data, 1, len, pipe);
      int status = pclose(pipe);
      return (status == 0) ? 0 : 1;
    }
  }
}

// Copy file contents
int copy_file_contents(const char *filename) {
  FILE *file = fopen(filename, "rb");
  if (!file) {
    fprintf(stderr, "Error: File '%s' not found.\n", filename);
    return 1;
  }

  fseek(file, 0, SEEK_END);
  long file_size = ftell(file);
  fseek(file, 0, SEEK_SET);

  unsigned char *buffer = malloc(file_size);
  if (!buffer) {
    fclose(file);
    return 1;
  }

  fread(buffer, 1, file_size, file);
  fclose(file);

#ifndef SUPPORT_IMAGE
  const char *mime = detect_mime_type(buffer, file_size, filename);
  if (is_image_mime(mime)) {
    fprintf(stderr, "Error: Image support not compiled in this build of unicp.\n");
    free(buffer);
    return 1;
  }
#endif

  int result = send_to_clipboard(buffer, file_size, filename);
  free(buffer);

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
  printf("unicp version 1.0.0\n");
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
#else
  fprintf(stderr, "  %s -f <filename>  (Copy text file contents)\n",
          prog_name);
#endif
  fprintf(stderr, "  %s -p [target]    (Copy absolute path, defaults to '.')\n",
          prog_name);
  fprintf(stderr, "  %s -h, --help     (Show help)\n", prog_name);
  fprintf(stderr, "  %s -v, --version  (Show version and features)\n", prog_name);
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

  if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
    print_usage(argv[0]);
    return 0;
  } else if (strcmp(argv[1], "-v") == 0 || strcmp(argv[1], "--version") == 0) {
    print_version();
    return 0;
  }

  if (strcmp(argv[1], "-f") == 0) {
    if (argc < 3) {
      fprintf(stderr, "Usage: %s -f <filename>\n", argv[0]);
      return 1;
    }
    return copy_file_contents(argv[2]);
  } else if (strcmp(argv[1], "-p") == 0) {
    const char *target = (argc >= 3) ? argv[2] : ".";
    return copy_absolute_path(target);
  } else {
    print_usage(argv[0]);
    return 1;
  }
}
#endif
