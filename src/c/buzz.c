#include <pebble.h>

#define TOTAL_SECONDS (60 * 60)
#define MILESTONE_SECONDS (10 * 60)
#define MILESTONE_COUNT (TOTAL_SECONDS / MILESTONE_SECONDS)

#define PULSE_ON_MS 120
#define PULSE_GAP_MS 280

// The ring hugs the screen edge and stays thin so the display reads as a plain
// watchface rather than a timer. Six pixels is the narrowest thickness that
// still renders clearly against the black background.
#define RING_THICKNESS 6

static Window *s_window;
static Layer *s_ring_layer;
static TextLayer *s_clock_layer;
static char s_clock_buffer[16];

static time_t s_start_time;
static int s_next_milestone_seconds = MILESTONE_SECONDS;
static bool s_timer_running = true;

// One read-only on/off sequence serves every milestone: N pulses use the first
// 2N - 1 segments. It must be static because the vibe driver reads it after
// the enqueue call returns, and it is never written, so overlapping queued
// patterns cannot corrupt each other.
static const uint32_t s_pulse_segments[2 * MILESTONE_COUNT - 1] = {
    PULSE_ON_MS, PULSE_GAP_MS, PULSE_ON_MS, PULSE_GAP_MS, PULSE_ON_MS,
    PULSE_GAP_MS, PULSE_ON_MS, PULSE_GAP_MS, PULSE_ON_MS, PULSE_GAP_MS,
    PULSE_ON_MS};

static int session_elapsed_seconds(void) {
  // Wall-clock elapsed time keeps the milestones on schedule even if a tick
  // is missed.
  int elapsed = (int)(time(NULL) - s_start_time);
  if (elapsed < 0) {
    return 0;
  }
  if (elapsed > TOTAL_SECONDS) {
    return TOTAL_SECONDS;
  }
  return elapsed;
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

static void update_clock(void) {
  // This honours the user's 12/24h preference and appends AM/PM for 12h, which
  // a watchface needs to distinguish e.g. 1:00 AM from 1:00 PM.
  clock_copy_time_string(s_clock_buffer, sizeof(s_clock_buffer));
  text_layer_set_text(s_clock_layer, s_clock_buffer);
}

static void ring_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, GColorDarkGray);
  graphics_fill_radial(ctx, bounds, GOvalScaleModeFitCircle, RING_THICKNESS,
                       DEG_TO_TRIGANGLE(0),
                       DEG_TO_TRIGANGLE(360 * session_elapsed_seconds() /
                                        TOTAL_SECONDS));
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  // The clock and the ring only change once a minute, so the once-per-second
  // handler does no redraw work on seconds ticks.
  if (units_changed & MINUTE_UNIT) {
    update_clock();
    layer_mark_dirty(s_ring_layer);
  }

  if (!s_timer_running) {
    return;
  }

  int elapsed_seconds = session_elapsed_seconds();
  while (s_next_milestone_seconds <= elapsed_seconds) {
    pulse_for_milestone(s_next_milestone_seconds);
    if (s_next_milestone_seconds == TOTAL_SECONDS) {
      s_timer_running = false;
      return;
    }
    s_next_milestone_seconds += MILESTONE_SECONDS;
  }
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  s_ring_layer = layer_create(bounds);
  layer_set_update_proc(s_ring_layer, ring_update_proc);
  layer_add_child(root, s_ring_layer);

  GFont clock_font = fonts_get_system_font(FONT_KEY_BITHAM_42_BOLD);
  GSize clock_size = graphics_text_layout_get_content_size(
      "00:00 PM", clock_font, bounds, GTextOverflowModeFill,
      GTextAlignmentCenter);
  s_clock_layer = text_layer_create(
      GRect(0, (bounds.size.h - clock_size.h) / 2, bounds.size.w,
            clock_size.h + 4));
  text_layer_set_background_color(s_clock_layer, GColorClear);
  text_layer_set_text_color(s_clock_layer, GColorWhite);
  text_layer_set_text_alignment(s_clock_layer, GTextAlignmentCenter);
  text_layer_set_font(s_clock_layer, clock_font);
  layer_add_child(root, text_layer_get_layer(s_clock_layer));
}

static void window_unload(Window *window) {
  layer_destroy(s_ring_layer);
  text_layer_destroy(s_clock_layer);
}

static void init(void) {
  s_start_time = time(NULL);

  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers){
                                           .load = window_load,
                                           .unload = window_unload,
                                       });
  window_stack_push(s_window, true);

  update_clock();
  tick_timer_service_subscribe(SECOND_UNIT, tick_handler);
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
