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

  // Allocate copies since setenv/unsetenv can modify the environment
  char *ssh_tty_copy = ssh_tty ? strdup(ssh_tty) : NULL;
  char *ssh_client_copy = ssh_client ? strdup(ssh_client) : NULL;

  // Test case 1: Neither is set
  unsetenv("SSH_TTY");
  unsetenv("SSH_CLIENT");
  assert(is_ssh_session() == false);

  // Test case 2: SSH_TTY is set
  setenv("SSH_TTY", "/dev/pts/1", 1);
  assert(is_ssh_session() == true);

  // Test case 3: SSH_CLIENT is set
  unsetenv("SSH_TTY");
  setenv("SSH_CLIENT", "192.168.1.1 12345 22", 1);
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
}

int main(void) {
  printf("Running tests...\n");

  test_base64_encode();
  test_detect_mime_type();
  test_is_image_mime();
  test_is_ssh_session();

  printf("All tests passed successfully!\n");
  return 0;
}
