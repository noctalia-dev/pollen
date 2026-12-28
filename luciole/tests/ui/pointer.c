// A virtual mouse for session.sh, which lists the steps it takes as arguments.
#include "virtual-pointer.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

static struct zwlr_virtual_pointer_manager_v1* manager;
static struct wl_seat* seat;

static void add(void* data, struct wl_registry* registry, uint32_t name, const char* interface, uint32_t version) {
  if (!strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name)) {
    manager = wl_registry_bind(registry, name, &zwlr_virtual_pointer_manager_v1_interface, 1);
  } else if (!strcmp(interface, wl_seat_interface.name)) {
    seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
  }
}
static void removed(void* data, struct wl_registry* registry, uint32_t name) {}
static const struct wl_registry_listener listener = {add, removed};

static uint32_t now(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static uint32_t button(char name) {
  return name == 'R' ? BTN_RIGHT : name == 'M' ? BTN_MIDDLE : name == 'B' ? BTN_SIDE : BTN_LEFT;
}

int main(int count, char** steps) {
  struct wl_display* display = wl_display_connect(NULL);
  if (!display) {
    fputs("pointer: no compositor\n", stderr);
    return 1;
  }
  wl_registry_add_listener(wl_display_get_registry(display), &listener, NULL);
  wl_display_roundtrip(display);
  if (!manager || !seat) {
    fputs("pointer: the compositor offers no virtual pointer\n", stderr);
    return 1;
  }
  struct zwlr_virtual_pointer_v1* pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(manager, seat);
  wl_display_roundtrip(display);
  usleep(100000);
  for (int i = 1; i < count; i++) {
    const char* step = steps[i];
    int x, y;
    if (!strcmp(step, "wait")) {
      usleep(500000);
      continue;
    }
    if (!strncmp(step, "down", 4)) {
      zwlr_virtual_pointer_v1_button(pointer, now(), button(step[4]), 1);
    } else if (!strncmp(step, "up", 2)) {
      zwlr_virtual_pointer_v1_button(pointer, now(), button(step[2]), 0);
    } else if (!strncmp(step, "scroll", 6)) {
      const int clicks = atoi(step + 6);
      zwlr_virtual_pointer_v1_axis_source(pointer, 0);
      zwlr_virtual_pointer_v1_axis_discrete(pointer, now(), 0, wl_fixed_from_int(15 * clicks), clicks);
    } else if (sscanf(step, "%d,%d", &x, &y) == 2) {
      zwlr_virtual_pointer_v1_motion_absolute(pointer, now(), x, y, 1280, 720);
    } else {
      fprintf(stderr, "pointer: unknown step %s\n", step);
      return 1;
    }
    zwlr_virtual_pointer_v1_frame(pointer);
    wl_display_roundtrip(display);
    usleep(60000);
  }
  zwlr_virtual_pointer_v1_destroy(pointer);
  wl_display_roundtrip(display);
  return 0;
}
