#include <pebble.h>

#define TOTAL_SECONDS (60 * 60)
#define MILESTONE_SECONDS (10 * 60)
#define MILESTONE_COUNT (TOTAL_SECONDS / MILESTONE_SECONDS)

#define PULSE_ON_MS 120
#define PULSE_GAP_MS 280

static Window *s_window;
static TextLayer *s_minutes_layer;
static TextLayer *s_label_layer;
static TextLayer *s_done_layer;
static char s_minutes_buffer[12];

static time_t s_start_time;
static int s_next_milestone_seconds = MILESTONE_SECONDS;
static int s_displayed_minutes = -1;

// One read-only on/off sequence serves every milestone: N pulses use the first
// 2N - 1 segments. It must be static because the vibe driver reads it after
// the enqueue call returns, and it is never written, so overlapping queued
// patterns cannot corrupt each other.
static const uint32_t s_pulse_segments[2 * MILESTONE_COUNT - 1] = {
    PULSE_ON_MS, PULSE_GAP_MS, PULSE_ON_MS, PULSE_GAP_MS, PULSE_ON_MS,
    PULSE_GAP_MS, PULSE_ON_MS, PULSE_GAP_MS, PULSE_ON_MS, PULSE_GAP_MS,
    PULSE_ON_MS};

static TextLayer *create_centered_text_layer(GFont font, const char *sample,
                                             int top, GRect bounds) {
  GSize size = graphics_text_layout_get_content_size(
      sample, font, bounds, GTextOverflowModeFill, GTextAlignmentCenter);
  TextLayer *layer = text_layer_create(
      GRect(0, top, bounds.size.w, size.h + 2));
  text_layer_set_background_color(layer, GColorClear);
  text_layer_set_text_alignment(layer, GTextAlignmentCenter);
  text_layer_set_font(layer, font);
  return layer;
}

static void show_done(void) {
  layer_set_hidden(text_layer_get_layer(s_minutes_layer), true);
  layer_set_hidden(text_layer_get_layer(s_label_layer), true);
  layer_set_hidden(text_layer_get_layer(s_done_layer), false);
}

static void pulse_for_milestone(int elapsed_seconds) {
  int pulse_count = elapsed_seconds / MILESTONE_SECONDS;
  VibePattern pattern = {
      .durations = s_pulse_segments,
      .num_segments = 2 * pulse_count - 1,
  };
  APP_LOG(APP_LOG_LEVEL_INFO, "Pulse event: %d seconds elapsed, %d short pulses",
          elapsed_seconds, pulse_count);
  vibes_enqueue_custom_pattern(pattern);
}

static void update_minutes_left(int minutes_left) {
  if (minutes_left == s_displayed_minutes) {
    return;
  }
  s_displayed_minutes = minutes_left;
  snprintf(s_minutes_buffer, sizeof(s_minutes_buffer), "%d", minutes_left);
  text_layer_set_text(s_minutes_layer, s_minutes_buffer);
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  // Wall-clock elapsed time keeps the milestones on schedule even if a tick is missed.
  int elapsed_seconds = (int)(time(NULL) - s_start_time);
  int remaining_seconds = TOTAL_SECONDS - elapsed_seconds;
  if (remaining_seconds < 0) {
    remaining_seconds = 0;
  }
  update_minutes_left((remaining_seconds + 59) / 60);

  while (s_next_milestone_seconds <= elapsed_seconds) {
    pulse_for_milestone(s_next_milestone_seconds);
    if (s_next_milestone_seconds == TOTAL_SECONDS) {
      show_done();
      tick_timer_service_unsubscribe();
      return;
    }
    s_next_milestone_seconds += MILESTONE_SECONDS;
  }
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  GFont number_font =
      fonts_get_system_font(FONT_KEY_LECO_60_BOLD_NUMBERS_AM_PM);
  GFont label_font = fonts_get_system_font(FONT_KEY_GOTHIC_18);
  GFont done_font = fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD);

  GSize number_size = graphics_text_layout_get_content_size(
      "60", number_font, bounds, GTextOverflowModeFill, GTextAlignmentCenter);
  GSize label_size = graphics_text_layout_get_content_size(
      "minutes left", label_font, bounds, GTextOverflowModeFill,
      GTextAlignmentCenter);
  int gap = 4;
  int block_height = number_size.h + gap + label_size.h;
  int top = (bounds.size.h - block_height) / 2;

  s_minutes_layer = create_centered_text_layer(number_font, "60", top, bounds);
  layer_add_child(root, text_layer_get_layer(s_minutes_layer));

  s_label_layer = create_centered_text_layer(
      label_font, "minutes left", top + number_size.h + gap, bounds);
  text_layer_set_text(s_label_layer, "minutes left");
  layer_add_child(root, text_layer_get_layer(s_label_layer));

  s_done_layer = create_centered_text_layer(
      done_font, "Done", (bounds.size.h - 50) / 2, bounds);
  text_layer_set_text(s_done_layer, "Done");
  layer_add_child(root, text_layer_get_layer(s_done_layer));
  layer_set_hidden(text_layer_get_layer(s_done_layer), true);
}

static void window_unload(Window *window) {
  text_layer_destroy(s_minutes_layer);
  text_layer_destroy(s_label_layer);
  text_layer_destroy(s_done_layer);
}

static void init(void) {
  s_start_time = time(NULL);

  s_window = window_create();
  window_set_window_handlers(s_window, (WindowHandlers){
                                           .load = window_load,
                                           .unload = window_unload,
                                       });
  window_stack_push(s_window, true);

  tick_timer_service_subscribe(SECOND_UNIT, tick_handler);
  update_minutes_left((TOTAL_SECONDS + 59) / 60);
}

static void deinit(void) {
  tick_timer_service_unsubscribe();
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
