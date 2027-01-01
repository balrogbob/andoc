/* SPDX-FileCopyrightText: 2026 Joshua Richards
 * SPDX-License-Identifier: Apache-2.0 */
/* net_unixfile.c - recognising the file behind an emulated AF_UNIX socket.
 * Kept apart from net_sock.c so that stat() does not pull in Winsock. */
#include "net_priv.h"

int __px_is_unix_socket_file(const px_wchar *wpath) {
  DWORD a = GetFileAttributesW(wpath);
  if (a == 0xFFFFFFFFu || !(a & FILE_ATTRIBUTE_SYSTEM) || (a & FILE_ATTRIBUTE_DIRECTORY))
    return 0;
  HANDLE h = CreateFileW(wpath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE)
    return 0;
  char buf[sizeof UNIX_MAGIC];
  DWORD n = 0;
  BOOL ok = ReadFile(h, buf, sizeof UNIX_MAGIC - 1, &n, NULL);
  CloseHandle(h);
  int r = ok && n == sizeof UNIX_MAGIC - 1;
  for (DWORD i = 0; r && i < n; i++)
    if (buf[i] != UNIX_MAGIC[i])
      r = 0;
  return r;
}
