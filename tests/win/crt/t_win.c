/* t_win.c - a window smoke test: register a class, create a window, paint with
 * StretchDIBits, pump a few messages and destroy it. Needs a display: without
 * $DISPLAY it prints "skip" and exits 0; with one, any failure is a failure.
 * crt_check.sh runs it under xvfb-run when no display is set. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char pixels[4 * 4 * 4];
static int painted;

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
  case WM_PAINT: {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 4;
    bi.bmiHeader.biHeight = -4;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    StretchDIBits(dc, 0, 0, 40, 40, 0, 0, 4, 4, pixels, &bi, DIB_RGB_COLORS, SRCCOPY);
    EndPaint(hwnd, &ps);
    painted++;
    return 0;
  }
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcA(hwnd, msg, wp, lp);
}

int main(void) {
  if (!getenv("DISPLAY")) {
    printf("skip window (no DISPLAY)\n");
    return 0;
  }
  WNDCLASSEXA wc;
  memset(&wc, 0, sizeof wc);
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandleA(NULL);
  wc.lpszClassName = "andocCrtSmoke";
  wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
  if (!RegisterClassExA(&wc)) {
    printf("FAIL RegisterClassEx (%lu)\n", (unsigned long)GetLastError());
    return 1;
  }
  /* Under a bare Xvfb (no window manager), Wine sometimes fails the first
   * CreateWindowEx right after startup (ERROR_INVALID_WINDOW_HANDLE, timing in
   * its X11 driver). A few retries with a short wait make the test reliable;
   * the attempt count is printed so a regression shows up. */
  HWND hwnd = NULL;
  int attempt;
  for (attempt = 1; attempt <= 5 && !hwnd; attempt++) {
    hwnd = CreateWindowExA(0, "andocCrtSmoke", "smoke", WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT, 200, 120, NULL, NULL,
                           wc.hInstance, NULL);
    if (!hwnd)
      Sleep(200);
  }
  printf("create attempts %d\n", attempt - 1);
  if (!hwnd) {
    /* a display is present, so this is a failure, not a skip */
    printf("FAIL CreateWindowEx (%lu)\n", (unsigned long)GetLastError());
    return 1;
  }
  ShowWindow(hwnd, SW_SHOWNORMAL);
  UpdateWindow(hwnd);
  MSG msg;
  for (int i = 0; i < 50 && painted == 0; i++) {
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
    }
    Sleep(10);
  }
  DestroyWindow(hwnd);
  while (GetMessageA(&msg, NULL, 0, 0) > 0) {
    DispatchMessageA(&msg);
  }
  printf("window painted %s\n", painted ? "ok" : "FAIL");
  return painted ? 0 : 1;
}
