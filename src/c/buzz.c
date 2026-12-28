#include <pebble.h>

#define TEST_TOTAL_SECONDS (6 * 60)
#define TEST_MILESTONE_SECONDS 60

#define PULSE_GAP_MS 280
#define PREVIEW_DELAY_MS 3000
#define VIBE_DURATION_MARGIN_MS 50

#define DEFAULT_INTERVAL_MINUTES 10
#define DEFAULT_MILESTONE_COUNT 6
#define DEFAULT_SHORT_PULSE_MS 60
#define DEFAULT_LONG_PULSE_MS 400

#define MIN_INTERVAL_MINUTES 1
#define MAX_INTERVAL_MINUTES 20
#define MIN_MILESTONE_COUNT 1
#define MAX_MILESTONE_COUNT 10
#define MIN_SHORT_PULSE_MS 20
#define MAX_SHORT_PULSE_MS 200
#define SHORT_PULSE_STEP_MS 10
#define MIN_LONG_PULSE_MS 100
#define MAX_LONG_PULSE_MS 600
#define LONG_PULSE_STEP_MS 20

#define SETTINGS_STORAGE_KEY 1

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

typedef struct {
  int interval_minutes;
  int milestone_count;
  int short_pulse_ms;
  int long_pulse_ms;
} Settings;

enum { MODE_NORMAL, MODE_TEST, MODE_COUNT };

// The firmware drops every step of a pattern enqueued while another pattern is
// already in progress, so real alerts need to cancel an active preview first.
enum { VIBE_NONE, VIBE_PREVIEW, VIBE_ALERT };

static Mode s_modes[MODE_COUNT] = {
    {DEFAULT_INTERVAL_MINUTES * DEFAULT_MILESTONE_COUNT * 60,
     DEFAULT_INTERVAL_MINUTES * 60, GColorDarkGray},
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

static int s_vibe_kind = VIBE_NONE;
static AppTimer *s_vibe_timer;
static AppTimer *s_alert_timer;
static AppTimer *s_preview_timer;
static bool s_preview_deferred;

static Settings s_settings;

// The firmware reads the durations array after the enqueue call returns, so
// each pattern kind gets its own static buffer.
static uint32_t s_alert_segments[2 * MAX_MILESTONE_COUNT - 1];
static uint32_t s_preview_segments[5];

static int session_elapsed_seconds(void) {
  // Wall-clock elapsed time keeps the milestones on schedule even if a tick
  // is missed.
  int elapsed = (int)(time(NULL) - s_start_time);
  if (elapsed < 0) {
    return 0;
  }
  return elapsed;
}

static void settings_set_defaults(Settings *settings) {
  settings->interval_minutes = DEFAULT_INTERVAL_MINUTES;
  settings->milestone_count = DEFAULT_MILESTONE_COUNT;
  settings->short_pulse_ms = DEFAULT_SHORT_PULSE_MS;
  settings->long_pulse_ms = DEFAULT_LONG_PULSE_MS;
}

static bool settings_valid(const Settings *settings) {
  return settings->interval_minutes >= MIN_INTERVAL_MINUTES &&
         settings->interval_minutes <= MAX_INTERVAL_MINUTES &&
         settings->milestone_count >= MIN_MILESTONE_COUNT &&
         settings->milestone_count <= MAX_MILESTONE_COUNT &&
         settings->short_pulse_ms >= MIN_SHORT_PULSE_MS &&
         settings->short_pulse_ms <= MAX_SHORT_PULSE_MS &&
         settings->short_pulse_ms % SHORT_PULSE_STEP_MS == 0 &&
         settings->long_pulse_ms >= MIN_LONG_PULSE_MS &&
         settings->long_pulse_ms <= MAX_LONG_PULSE_MS &&
         settings->long_pulse_ms % LONG_PULSE_STEP_MS == 0 &&
         settings->long_pulse_ms > settings->short_pulse_ms;
}

static void load_settings(void) {
  settings_set_defaults(&s_settings);
  if (!persist_exists(SETTINGS_STORAGE_KEY)) {
    return;
  }
  Settings stored;
  int bytes_read =
      persist_read_data(SETTINGS_STORAGE_KEY, &stored, sizeof(stored));
  if (bytes_read != (int)sizeof(stored) || !settings_valid(&stored)) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "Ignoring invalid stored settings");
    return;
  }
  s_settings = stored;
}

static bool save_settings(const Settings *settings) {
  int bytes_written =
      persist_write_data(SETTINGS_STORAGE_KEY, settings, sizeof(*settings));
  if (bytes_written != (int)sizeof(*settings)) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Failed to persist settings: %d",
            bytes_written);
    return false;
  }
  return true;
}

static bool tuple_get_int(const Tuple *tuple, int *value) {
  if (tuple->type == TUPLE_UINT) {
    switch (tuple->length) {
      case 1:
        *value = tuple->value->uint8;
        return true;
      case 2:
        *value = tuple->value->uint16;
        return true;
      case 4:
        *value = (int)tuple->value->uint32;
        return true;
      default:
        return false;
    }
  }
  if (tuple->type == TUPLE_INT) {
    switch (tuple->length) {
      case 1:
        *value = tuple->value->int8;
        return true;
      case 2:
        *value = tuple->value->int16;
        return true;
      case 4:
        *value = tuple->value->int32;
        return true;
      default:
        return false;
    }
  }
  return false;
}

static bool read_settings_int(DictionaryIterator *iterator, uint32_t key,
                              int *value) {
  Tuple *tuple = dict_find(iterator, key);
  return tuple != NULL && tuple_get_int(tuple, value);
}

static void schedule_preview(void);

static void inbox_received_handler(DictionaryIterator *iterator,
                                   void *context) {
  Settings received;
  if (!read_settings_int(iterator, MESSAGE_KEY_INTERVAL_MINUTES,
                         &received.interval_minutes) ||
      !read_settings_int(iterator, MESSAGE_KEY_MILESTONE_COUNT,
                         &received.milestone_count) ||
      !read_settings_int(iterator, MESSAGE_KEY_SHORT_PULSE_MS,
                         &received.short_pulse_ms) ||
      !read_settings_int(iterator, MESSAGE_KEY_LONG_PULSE_MS,
                         &received.long_pulse_ms)) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "Ignoring incomplete settings message");
    return;
  }
  if (!settings_valid(&received)) {
    APP_LOG(APP_LOG_LEVEL_WARNING, "Ignoring invalid settings message");
    return;
  }
  if (save_settings(&received)) {
    s_settings = received;
    schedule_preview();
  }
}

static uint32_t pattern_duration_ms(const uint32_t *segments,
                                    uint32_t segment_count) {
  uint32_t duration_ms = 0;
  for (uint32_t i = 0; i < segment_count; i++) {
    duration_ms += segments[i];
  }
  return duration_ms;
}

static uint32_t max_alert_pattern_duration_ms(void) {
  uint32_t max_duration_ms = 0;
  for (int pulse_count = 1; pulse_count <= MAX_MILESTONE_COUNT;
       pulse_count++) {
    int long_count = pulse_count / 5;
    int short_count = pulse_count % 5;
    int emitted_count = long_count + short_count;
    uint32_t duration_ms =
        long_count * s_settings.long_pulse_ms +
        short_count * s_settings.short_pulse_ms +
        (emitted_count - 1) * PULSE_GAP_MS;
    if (duration_ms > max_duration_ms) {
      max_duration_ms = duration_ms;
    }
  }
  return max_duration_ms;
}

static void cancel_active_preview(void) {
  if (s_vibe_timer != NULL) {
    app_timer_cancel(s_vibe_timer);
    s_vibe_timer = NULL;
  }
  vibes_cancel();
  s_vibe_kind = VIBE_NONE;
}

static void preview_vibe_timer_handler(void *data) {
  s_vibe_timer = NULL;
  if (s_vibe_kind == VIBE_PREVIEW) {
    s_vibe_kind = VIBE_NONE;
  }
}

static void play_preview_pattern(void) {
  s_preview_segments[0] = s_settings.long_pulse_ms;
  s_preview_segments[1] = PULSE_GAP_MS;
  s_preview_segments[2] = s_settings.short_pulse_ms;
  s_preview_segments[3] = PULSE_GAP_MS;
  s_preview_segments[4] = s_settings.short_pulse_ms;
  VibePattern pattern = {
      .durations = s_preview_segments,
      .num_segments = ARRAY_LENGTH(s_preview_segments),
  };
  vibes_enqueue_custom_pattern(pattern);
  s_vibe_kind = VIBE_PREVIEW;
  s_vibe_timer = app_timer_register(
      pattern_duration_ms(s_preview_segments,
                          ARRAY_LENGTH(s_preview_segments)) +
          VIBE_DURATION_MARGIN_MS,
      preview_vibe_timer_handler, NULL);
}

static void alert_vibe_timer_handler(void *data) {
  s_alert_timer = NULL;
  s_vibe_kind = VIBE_NONE;
  if (s_preview_deferred) {
    s_preview_deferred = false;
    play_preview_pattern();
  }
}

static void play_alert_pattern(const uint32_t *segments,
                               uint32_t segment_count) {
  if (s_vibe_kind == VIBE_PREVIEW) {
    // Interrupted previews replay in full after the alert finishes.
    s_preview_deferred = true;
    cancel_active_preview();
  }
  bool overlapping_alert = (s_vibe_kind == VIBE_ALERT);
  VibePattern pattern = {
      .durations = segments,
      .num_segments = segment_count,
  };
  vibes_enqueue_custom_pattern(pattern);
  s_vibe_kind = VIBE_ALERT;
  if (s_alert_timer != NULL) {
    app_timer_cancel(s_alert_timer);
    s_alert_timer = NULL;
  }
  uint32_t duration_ms = overlapping_alert
                             ? max_alert_pattern_duration_ms()
                             : pattern_duration_ms(segments, segment_count);
  s_alert_timer = app_timer_register(
      duration_ms + VIBE_DURATION_MARGIN_MS, alert_vibe_timer_handler, NULL);
}

static void preview_timer_handler(void *data) {
  s_preview_timer = NULL;
  if (s_vibe_kind == VIBE_ALERT) {
    // A blocked preview plays after the alert ends.
    s_preview_deferred = true;
    return;
  }
  play_preview_pattern();
}

static void schedule_preview(void) {
  if (s_preview_timer != NULL) {
    app_timer_cancel(s_preview_timer);
    s_preview_timer = NULL;
  }
  s_preview_deferred = false;
  if (s_vibe_kind == VIBE_PREVIEW) {
    cancel_active_preview();
  }
  s_preview_timer =
      app_timer_register(PREVIEW_DELAY_MS, preview_timer_handler, NULL);
}

static void pulse(int pulse_count) {
  int long_count = pulse_count / 5;
  int short_count = pulse_count % 5;
  uint32_t segment_count = 0;
  for (int i = 0; i < long_count; i++) {
    if (segment_count > 0) {
      s_alert_segments[segment_count++] = PULSE_GAP_MS;
    }
    s_alert_segments[segment_count++] = s_settings.long_pulse_ms;
  }
  for (int i = 0; i < short_count; i++) {
    if (segment_count > 0) {
      s_alert_segments[segment_count++] = PULSE_GAP_MS;
    }
    s_alert_segments[segment_count++] = s_settings.short_pulse_ms;
  }
  play_alert_pattern(s_alert_segments, segment_count);
}

static void pulse_for_milestone(int elapsed_seconds) {
  const Mode *mode = &s_modes[s_mode_index];
  int pulse_count = elapsed_seconds / mode->milestone_seconds;
  APP_LOG(APP_LOG_LEVEL_INFO, "Pulse event: %d seconds elapsed, %d pulses",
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

static void configure_normal_session(void) {
  Mode *mode = &s_modes[MODE_NORMAL];
  mode->milestone_seconds = s_settings.interval_minutes * 60;
  mode->total_seconds = mode->milestone_seconds * s_settings.milestone_count;
  mode->ring_color = GColorDarkGray;
}

static void start_session(void) {
  if (s_mode_index == MODE_NORMAL) {
    configure_normal_session();
  }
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
  int elapsed_seconds = session_elapsed_seconds();
  if (s_mode_index == MODE_TEST &&
      elapsed_seconds >= 2 * mode->total_seconds) {
    int skipped_cycles = elapsed_seconds / mode->total_seconds - 1;
    s_start_time += skipped_cycles * mode->total_seconds;
    s_next_milestone_seconds = mode->milestone_seconds;
    elapsed_seconds = session_elapsed_seconds();
  }
  bool milestone_reached = false;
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
  load_settings();

  app_message_register_inbox_received(inbox_received_handler);
  AppMessageResult message_result =
      app_message_open(APP_MESSAGE_INBOX_SIZE_MINIMUM,
                       APP_MESSAGE_OUTBOX_SIZE_MINIMUM);
  if (message_result != APP_MSG_OK) {
    APP_LOG(APP_LOG_LEVEL_ERROR, "Failed to open AppMessage: %d",
            message_result);
  }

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
  if (s_preview_timer != NULL) {
    app_timer_cancel(s_preview_timer);
  }
  if (s_vibe_timer != NULL) {
    app_timer_cancel(s_vibe_timer);
  }
  if (s_alert_timer != NULL) {
    app_timer_cancel(s_alert_timer);
  }
  app_message_deregister_callbacks();
  tick_timer_service_unsubscribe();
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
