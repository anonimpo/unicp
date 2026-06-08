#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <assert.h>

// Declare functions to test from main.c
char *base64_encode(const unsigned char *data, size_t input_length,
                    size_t *output_length);
bool is_ssh_session(void);
const char *detect_mime_type(const unsigned char *data, size_t len,
                             const char *filename);
bool is_image_mime(const char *mime);

typedef int (*base64_write_fn)(const char *data, size_t len, void *ctx);

typedef struct {
  unsigned char pending[3];
  size_t pending_len;
  base64_write_fn write;
  void *ctx;
} base64_stream_t;

void base64_stream_init(base64_stream_t *stream, base64_write_fn write,
                        void *ctx);
int base64_stream_update(base64_stream_t *stream, const unsigned char *data,
                         size_t len);
int base64_stream_finish(base64_stream_t *stream);


typedef struct {
  char data[1024];
  size_t len;
} test_buffer_t;

static int test_buffer_write(const char *data, size_t len, void *ctx) {
  test_buffer_t *buf = (test_buffer_t *)ctx;
  if (buf->len + len >= sizeof(buf->data))
    return 1;
  memcpy(buf->data + buf->len, data, len);
  buf->len += len;
  buf->data[buf->len] = '\0';
  return 0;
}

void test_base64_stream_encode(void) {
  printf("Testing base64_stream_encode...\n");

  const unsigned char input[] = "abcdefghijklmnop";
  size_t expected_len;
  char *expected = base64_encode(input, strlen((const char *)input),
                                 &expected_len);
  assert(expected != NULL);

  test_buffer_t out = {{0}, 0};
  base64_stream_t stream;
  base64_stream_init(&stream, test_buffer_write, &out);
  assert(base64_stream_update(&stream, input, 16) == 0);
  assert(base64_stream_update(&stream, input + 16, 0) == 0);
  assert(base64_stream_finish(&stream) == 0);
  assert(strcmp(out.data, expected) == 0);
  free(expected);

  const unsigned char uri_input[] = "abcdefg";
  char *inner = base64_encode(uri_input, strlen((const char *)uri_input),
                              &expected_len);
  assert(inner != NULL);

  char raw_uri[128];
  int raw_uri_len = snprintf(raw_uri, sizeof(raw_uri), "data:text/plain;base64,%s",
                             inner);
  assert(raw_uri_len > 0 && (size_t)raw_uri_len < sizeof(raw_uri));
  expected = base64_encode((const unsigned char *)raw_uri, (size_t)raw_uri_len,
                           &expected_len);
  assert(expected != NULL);

  test_buffer_t nested_out = {{0}, 0};
  test_buffer_t inner_out = {{0}, 0};
  base64_stream_t outer;
  base64_stream_t inner_stream;
  base64_stream_init(&outer, test_buffer_write, &nested_out);
  assert(base64_stream_update(&outer, (const unsigned char *)"data:text/plain;base64,",
                              strlen("data:text/plain;base64,")) == 0);
  base64_stream_init(&inner_stream, test_buffer_write, &inner_out);
  assert(base64_stream_update(&inner_stream, uri_input, 2) == 0);
  assert(base64_stream_update(&inner_stream, uri_input + 2, 5) == 0);
  assert(base64_stream_finish(&inner_stream) == 0);
  assert(base64_stream_update(&outer, (const unsigned char *)inner_out.data,
                              inner_out.len) == 0);
  assert(base64_stream_finish(&outer) == 0);
  assert(strcmp(nested_out.data, expected) == 0);

  free(inner);
  free(expected);
}

void test_base64_encode(void) {
  printf("Testing base64_encode...\n");
  
  size_t out_len;
  char *result;

  // Test 1: Empty input
  result = base64_encode((const unsigned char *)"", 0, &out_len);
  assert(result != NULL);
  assert(out_len == 0);
  assert(strcmp(result, "") == 0);
  free(result);

  // Test 2: Single byte (requires padding)
  result = base64_encode((const unsigned char *)"f", 1, &out_len);
  assert(result != NULL);
  assert(out_len == 4);
  assert(strcmp(result, "Zg==") == 0);
  free(result);

  // Test 3: Two bytes (requires padding)
  result = base64_encode((const unsigned char *)"fo", 2, &out_len);
  assert(result != NULL);
  assert(out_len == 4);
  assert(strcmp(result, "Zm8=") == 0);
  free(result);

  // Test 4: Three bytes (no padding)
  result = base64_encode((const unsigned char *)"foo", 3, &out_len);
  assert(result != NULL);
  assert(out_len == 4);
  assert(strcmp(result, "Zm9v") == 0);
  free(result);

  // Test 5: Four bytes (requires padding)
  result = base64_encode((const unsigned char *)"foob", 4, &out_len);
  assert(result != NULL);
  assert(out_len == 8);
  assert(strcmp(result, "Zm9vYg==") == 0);
  free(result);

  // Test 6: Five bytes (requires padding)
  result = base64_encode((const unsigned char *)"fooba", 5, &out_len);
  assert(result != NULL);
  assert(out_len == 8);
  assert(strcmp(result, "Zm9vYmE=") == 0);
  free(result);

  // Test 7: Six bytes (no padding)
  result = base64_encode((const unsigned char *)"foobar", 6, &out_len);
  assert(result != NULL);
  assert(out_len == 8);
  assert(strcmp(result, "Zm9vYmFy") == 0);
  free(result);
}

void test_detect_mime_type(void) {
  printf("Testing detect_mime_type...\n");

  // PNG magic bytes
  unsigned char png_data[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
  assert(strcmp(detect_mime_type(png_data, sizeof(png_data), NULL), "image/png") == 0);

  // JPEG magic bytes
  unsigned char jpeg_data[] = {0xFF, 0xD8, 0xFF, 0xE0};
  assert(strcmp(detect_mime_type(jpeg_data, sizeof(jpeg_data), NULL), "image/jpeg") == 0);

  // GIF magic bytes
  unsigned char gif_data[] = {'G', 'I', 'F', '8', '3', 'a'};
  assert(strcmp(detect_mime_type(gif_data, sizeof(gif_data), NULL), "image/gif") == 0);

  // Fallback to filename extension
  assert(strcmp(detect_mime_type(NULL, 0, "test.png"), "image/png") == 0);
  assert(strcmp(detect_mime_type(NULL, 0, "test.PNG"), "image/png") == 0);
  assert(strcmp(detect_mime_type(NULL, 0, "test.jpg"), "image/jpeg") == 0);
  assert(strcmp(detect_mime_type(NULL, 0, "test.JPEG"), "image/jpeg") == 0);
  assert(strcmp(detect_mime_type(NULL, 0, "test.gif"), "image/gif") == 0);

  // Fallback to text/plain
  assert(strcmp(detect_mime_type(NULL, 0, "test.txt"), "text/plain") == 0);
  assert(strcmp(detect_mime_type(NULL, 0, "noextension"), "text/plain") == 0);
}

void test_is_image_mime(void) {
  printf("Testing is_image_mime...\n");

  assert(is_image_mime("image/png") == true);
  assert(is_image_mime("image/jpeg") == true);
  assert(is_image_mime("image/gif") == true);
  assert(is_image_mime("text/plain") == false);
  assert(is_image_mime("application/octet-stream") == false);
}

void test_is_ssh_session(void) {
  printf("Testing is_ssh_session...\n");

  // Save current environment to restore later
  char *ssh_tty = getenv("SSH_TTY");
  char *ssh_client = getenv("SSH_CLIENT");
  char *ssh_connection = getenv("SSH_CONNECTION");

  // Allocate copies since setenv/unsetenv can modify the environment
  char *ssh_tty_copy = ssh_tty ? strdup(ssh_tty) : NULL;
  char *ssh_client_copy = ssh_client ? strdup(ssh_client) : NULL;
  char *ssh_connection_copy =
      ssh_connection ? strdup(ssh_connection) : NULL;

  // Test case 1: Neither is set
  unsetenv("SSH_TTY");
  unsetenv("SSH_CLIENT");
  unsetenv("SSH_CONNECTION");
  assert(is_ssh_session() == false);

  // Test case 2: SSH_TTY is set
  setenv("SSH_TTY", "/dev/pts/1", 1);
  assert(is_ssh_session() == true);

  // Test case 3: SSH_CLIENT is set
  unsetenv("SSH_TTY");
  setenv("SSH_CLIENT", "192.168.1.1 12345 22", 1);
  assert(is_ssh_session() == true);

  // Test case 4: SSH_CONNECTION is set
  unsetenv("SSH_CLIENT");
  setenv("SSH_CONNECTION", "192.168.1.1 12345 192.168.1.2 22", 1);
  assert(is_ssh_session() == true);

  // Restore environment
  if (ssh_tty_copy) {
    setenv("SSH_TTY", ssh_tty_copy, 1);
    free(ssh_tty_copy);
  } else {
    unsetenv("SSH_TTY");
  }

  if (ssh_client_copy) {
    setenv("SSH_CLIENT", ssh_client_copy, 1);
    free(ssh_client_copy);
  } else {
    unsetenv("SSH_CLIENT");
  }

  if (ssh_connection_copy) {
    setenv("SSH_CONNECTION", ssh_connection_copy, 1);
    free(ssh_connection_copy);
  } else {
    unsetenv("SSH_CONNECTION");
  }
}

int main(void) {
  printf("Running tests...\n");

  test_base64_encode();
  test_base64_stream_encode();
  test_detect_mime_type();
  test_is_image_mime();
  test_is_ssh_session();

  printf("All tests passed successfully!\n");
  return 0;
}
