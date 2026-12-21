#include <pebble.h>

#define NORMAL_TOTAL_SECONDS (60 * 60)
#define NORMAL_MILESTONE_SECONDS (10 * 60)
#define TEST_TOTAL_SECONDS (6 * 60)
#define TEST_MILESTONE_SECONDS 60
#define MILESTONE_COUNT 6

// Short enough to feel like a tap: longer pulses felt like a buzz on the wrist.
#define PULSE_ON_MS 60
#define PULSE_GAP_MS 280

// The ring hugs the screen edge and stays thin so the display reads as a plain
// watchface rather than a timer. Six pixels is the narrowest thickness that
// still renders clearly against the black background.
#define RING_THICKNESS 6

// LECO_60's digits occupy the lower 42 px of the font's 60 px line box, so the
// line box needs to move up half of the 18 px blank band above them to centre
// the visible digits on the screen.
#define CLOCK_VISUAL_OFFSET_Y (-9)

typedef struct {
  int total_seconds;
  int milestone_seconds;
  GColor ring_color;
} Mode;

enum { MODE_NORMAL, MODE_TEST, MODE_COUNT };

static const Mode s_modes[MODE_COUNT] = {
    {NORMAL_TOTAL_SECONDS, NORMAL_MILESTONE_SECONDS, GColorDarkGray},
    {TEST_TOTAL_SECONDS, TEST_MILESTONE_SECONDS, GColorRed},
};

static Window *s_window;
static Layer *s_ring_layer;
static TextLayer *s_clock_layer;
static TextLayer *s_am_pm_layer;
static char s_clock_buffer[16];
static char s_am_pm_buffer[16];

static int s_mode_index = MODE_NORMAL;
static time_t s_start_time;
static int s_next_milestone_seconds;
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
  return elapsed;
}

static void pulse(int pulse_count) {
  VibePattern pattern = {
      .durations = s_pulse_segments,
      .num_segments = 2 * pulse_count - 1,
  };
  vibes_enqueue_custom_pattern(pattern);
}

static void pulse_for_milestone(int elapsed_seconds) {
  const Mode *mode = &s_modes[s_mode_index];
  int pulse_count = elapsed_seconds / mode->milestone_seconds;
  APP_LOG(APP_LOG_LEVEL_INFO, "Pulse event: %d seconds elapsed, %d short pulses",
          elapsed_seconds, pulse_count);
  pulse(pulse_count);
}

static void update_clock(void) {
  // The time uses the largest system numbers font so the widest times (12:58
  // and 20:08) still fit on one line inside the ring. In 12-hour mode the
  // suffix sits on a separate small line below so it does not widen the time
  // and the time keeps the same position in both formats.
  time_t now = time(NULL);
  struct tm *tick_time = localtime(&now);
  bool is_24h = clock_is_24h_style();
  strftime(s_clock_buffer, sizeof(s_clock_buffer), is_24h ? "%H:%M" : "%l:%M",
           tick_time);
  const char *time_text = s_clock_buffer;
  if (!is_24h && time_text[0] == ' ') {
    time_text++;
  }
  text_layer_set_text(s_clock_layer, time_text);

  if (is_24h) {
    text_layer_set_text(s_am_pm_layer, "");
  } else {
    strftime(s_am_pm_buffer, sizeof(s_am_pm_buffer), "%p", tick_time);
    text_layer_set_text(s_am_pm_layer, s_am_pm_buffer);
  }
}

static void ring_update_proc(Layer *layer, GContext *ctx) {
  GRect bounds = layer_get_bounds(layer);
  const Mode *mode = &s_modes[s_mode_index];
  int elapsed_seconds = session_elapsed_seconds();
  if (elapsed_seconds > mode->total_seconds) {
    elapsed_seconds = mode->total_seconds;
  }
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, mode->ring_color);
  graphics_fill_radial(ctx, bounds, GOvalScaleModeFitCircle, RING_THICKNESS,
                       DEG_TO_TRIGANGLE(0),
                       DEG_TO_TRIGANGLE(360 * elapsed_seconds /
                                        mode->total_seconds));
}

static void start_session(void) {
  const Mode *mode = &s_modes[s_mode_index];
  s_start_time = time(NULL);
  s_next_milestone_seconds = mode->milestone_seconds;
  s_timer_running = true;
  layer_mark_dirty(s_ring_layer);
}

static void toggle_mode(void) {
  s_mode_index = (s_mode_index + 1) % MODE_COUNT;
  start_session();
  // The new ring starts empty, so without a tap nothing confirms the switch.
  pulse(1);
}

static void select_long_click_handler(ClickRecognizerRef recognizer,
                                      void *context) {
  toggle_mode();
}

static void click_config_provider(void *context) {
  window_long_click_subscribe(BUTTON_ID_SELECT, 0, select_long_click_handler,
                              NULL);
}

static void tick_handler(struct tm *tick_time, TimeUnits units_changed) {
  // The clock and the ring change visibly only once a minute, so ordinary
  // seconds ticks do no redraw work. Milestones redraw the ring separately
  // below, because they rarely fall on a clock minute.
  bool minute_changed = (units_changed & MINUTE_UNIT) != 0;
  if (minute_changed) {
    update_clock();
    layer_mark_dirty(s_ring_layer);
  }

  if (!s_timer_running) {
    return;
  }

  const Mode *mode = &s_modes[s_mode_index];
  bool milestone_reached = false;
  int elapsed_seconds = session_elapsed_seconds();
  while (s_next_milestone_seconds <= elapsed_seconds) {
    pulse_for_milestone(s_next_milestone_seconds);
    milestone_reached = true;

    if (s_next_milestone_seconds == mode->total_seconds) {
      if (s_mode_index == MODE_NORMAL) {
        s_timer_running = false;
        break;
      }
      // Test mode repeats its cycle until the user leaves. Advancing the
      // start time by a whole cycle rather than to "now" keeps every later
      // milestone aligned with the original schedule when a tick arrives late.
      s_start_time += mode->total_seconds;
      s_next_milestone_seconds = mode->milestone_seconds;
      elapsed_seconds = session_elapsed_seconds();
      continue;
    }
    s_next_milestone_seconds += mode->milestone_seconds;
  }

  if (milestone_reached) {
    layer_mark_dirty(s_ring_layer);
  }
}

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  GRect bounds = layer_get_bounds(root);

  s_ring_layer = layer_create(bounds);
  layer_set_update_proc(s_ring_layer, ring_update_proc);
  layer_add_child(root, s_ring_layer);

  GFont clock_font =
      fonts_get_system_font(FONT_KEY_LECO_60_BOLD_NUMBERS_AM_PM);
  GSize clock_size = graphics_text_layout_get_content_size(
      "00:00", clock_font, bounds, GTextOverflowModeFill,
      GTextAlignmentCenter);
  int clock_y =
      (bounds.size.h - clock_size.h) / 2 + CLOCK_VISUAL_OFFSET_Y;
  s_clock_layer =
      text_layer_create(GRect(0, clock_y, bounds.size.w, clock_size.h + 4));
  text_layer_set_background_color(s_clock_layer, GColorClear);
  text_layer_set_text_color(s_clock_layer, GColorWhite);
  text_layer_set_text_alignment(s_clock_layer, GTextAlignmentCenter);
  text_layer_set_font(s_clock_layer, clock_font);
  layer_add_child(root, text_layer_get_layer(s_clock_layer));

  GFont am_pm_font = fonts_get_system_font(FONT_KEY_GOTHIC_24_BOLD);
  GSize am_pm_size = graphics_text_layout_get_content_size(
      "AM", am_pm_font, bounds, GTextOverflowModeFill, GTextAlignmentCenter);
  s_am_pm_layer = text_layer_create(
      GRect(0, clock_y + clock_size.h, bounds.size.w, am_pm_size.h + 4));
  text_layer_set_background_color(s_am_pm_layer, GColorClear);
  text_layer_set_text_color(s_am_pm_layer, GColorWhite);
  text_layer_set_text_alignment(s_am_pm_layer, GTextAlignmentCenter);
  text_layer_set_font(s_am_pm_layer, am_pm_font);
  layer_add_child(root, text_layer_get_layer(s_am_pm_layer));
}

static void window_unload(Window *window) {
  layer_destroy(s_ring_layer);
  text_layer_destroy(s_clock_layer);
  text_layer_destroy(s_am_pm_layer);
}

static void init(void) {
  s_window = window_create();
  window_set_background_color(s_window, GColorBlack);
  window_set_window_handlers(s_window, (WindowHandlers){
                                           .load = window_load,
                                           .unload = window_unload,
                                       });
  window_set_click_config_provider(s_window, click_config_provider);
  window_stack_push(s_window, true);

  start_session();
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
