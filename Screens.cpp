#include "Screens.h"
#include "images/AstonLogo.h"
#include "images/CruiseControl.h"
#include "images/tcs.h"
#include "images/flag.h"
#include "images/ExhaustBypass.h"
#include "images/TwoStep.h"
#include "images/PeakRecall.h"
#include "images/ClearPeakRecall.h"

// Screens
lv_obj_t *main_scr = NULL;
lv_obj_t *boot_scr1 = NULL;

// Labels updated by the main sketch
lv_obj_t *left_label_value = NULL;
lv_obj_t *right_label_value = NULL;
lv_obj_t *odometer_value = NULL;
lv_obj_t *trip_label = NULL;
lv_obj_t *trip_value = NULL;

// Labels only set here
static lv_obj_t *left_title_label = NULL;
static lv_obj_t *right_title_label = NULL;
static lv_obj_t *odometer_label = NULL;

// Status icons
lv_obj_t *cruise_control_img = NULL;
lv_obj_t *tcs_img = NULL;
lv_obj_t *launch_img = NULL;
lv_obj_t *exhaust_bypass_img = NULL;
lv_obj_t *two_step_img = NULL;
lv_obj_t *peak_recall_img = NULL;
lv_obj_t *logging_icon = NULL;
lv_obj_t *wifi_icon = NULL;

// ECU Warning labels (one per gauge half)
lv_obj_t *warning_label_left = NULL;
lv_obj_t *warning_label_right = NULL;

// Gauge containers (for background color control)
lv_obj_t *left_gauge_container = NULL;
lv_obj_t *right_gauge_container = NULL;

// Reusable style objects
static lv_style_t style_label_title;
static lv_style_t style_label_value;
static lv_style_t style_label_warning;
static bool styles_initialized = false;

void init_styles(void) {
  if (styles_initialized) return;
  
  // Style for title labels (28pt custom font, white text)
  lv_style_init(&style_label_title);
  lv_style_set_text_font(&style_label_title, &aston_28);
  lv_style_set_text_color(&style_label_title, lv_color_make(255, 255, 255));
  lv_style_set_text_opa(&style_label_title, LV_OPA_COVER); // Full opacity for smoother rendering
  
  // Style for value labels (48pt custom font, white text)
  lv_style_init(&style_label_value);
  lv_style_set_text_font(&style_label_value, &aston_48);
  lv_style_set_text_color(&style_label_value, lv_color_make(255, 255, 255));
  lv_style_set_text_opa(&style_label_value, LV_OPA_COVER); // Full opacity for smoother rendering
  
  // Style for warning labels (28pt custom font, red text, centered)
  lv_style_init(&style_label_warning);
  lv_style_set_text_font(&style_label_warning, &aston_28);
  lv_style_set_text_color(&style_label_warning, lv_color_make(255, 0, 0));
  lv_style_set_text_opa(&style_label_warning, LV_OPA_COVER);
  lv_style_set_text_align(&style_label_warning, LV_TEXT_ALIGN_CENTER);
  
  styles_initialized = true;
}

void boot_scr1_loaded_cb(lv_event_t *e)
{
  /* load default screen after 4000ms, then delete the boot screen to free its LVGL memory */
  lv_screen_load_anim(main_scr, LV_SCR_LOAD_ANIM_NONE, 0, 4000, true);
  boot_scr1 = NULL;  // Deleted by LVGL once main_scr loads; not used after this
}

// Callback when main screen is loaded (after boot screen)
void main_scr_loaded_cb(lv_event_t *e)
{
  on_main_screen_loaded();
}

// Helper function to create the two gauge containers (left and right halves of the 960x240 screen)
void create_gauge_containers(lv_obj_t *parent, bool store_refs) {
  lv_obj_t *left_gauge = lv_obj_create(parent);
  lv_obj_set_size(left_gauge, 348, 238);
  lv_obj_set_pos(left_gauge, 0, 2);
  lv_obj_set_style_bg_color(left_gauge, lv_color_make(0,0,0), LV_PART_MAIN);
  lv_obj_clear_flag(left_gauge, LV_OBJ_FLAG_SCROLLABLE);
  
  lv_obj_t *right_gauge = lv_obj_create(parent);
  lv_obj_set_size(right_gauge, 348, 238);
  lv_obj_set_pos(right_gauge, 582, 2);
  lv_obj_set_style_bg_color(right_gauge, lv_color_make(0,0,0), LV_PART_MAIN);
  lv_obj_clear_flag(right_gauge, LV_OBJ_FLAG_SCROLLABLE);
  
  if (store_refs) {
    left_gauge_container = left_gauge;
    right_gauge_container = right_gauge;
  }
}

// create the elements on the 1st splash screen
void boot_scr1_init(void)
{
  boot_scr1 = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(boot_scr1, lv_color_make(0,0,0), 0);

  create_gauge_containers(boot_scr1, false);

  lv_obj_t *aston_img = lv_image_create(boot_scr1);
  lv_image_set_src(aston_img, &AstonLogo);
  lv_obj_set_pos(aston_img, 20, 70);
  lv_obj_fade_in(aston_img, 1000, 0);

  lv_obj_t *power_label = lv_label_create(boot_scr1);
  lv_label_set_text_static(power_label, "Power");
  lv_obj_set_pos(power_label, 640, 55);
  lv_obj_add_style(power_label, &style_label_title, 0);
  lv_obj_fade_in(power_label, 1000, 0);

  lv_obj_t *beauty_label = lv_label_create(boot_scr1);
  lv_label_set_text_static(beauty_label, "Beauty");
  lv_obj_set_pos(beauty_label, 700, 105);
  lv_obj_add_style(beauty_label, &style_label_title, 0);
  lv_obj_fade_in(beauty_label, 1000, 800);

  lv_obj_t *soul_label = lv_label_create(boot_scr1);
  lv_label_set_text_static(soul_label, "Soulless");
  lv_obj_set_pos(soul_label, 755, 155);
  lv_obj_add_style(soul_label, &style_label_title, 0);
  lv_obj_fade_in(soul_label, 1000, 1600);  

  lv_obj_add_event_cb(boot_scr1, boot_scr1_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
}

// Create the single main screen with reusable labels (960x240 landscape)
void main_scr_init(void) {
  main_scr = lv_obj_create(NULL);
  lv_obj_set_style_bg_color(main_scr, lv_color_make(0,0,0), 0);

  create_gauge_containers(main_scr, true);

  // Title labels for left and right gauges
  left_title_label = lv_label_create(main_scr);
  lv_label_set_text(left_title_label, " ");
  lv_obj_set_pos(left_title_label, 30, 30);
  lv_obj_add_style(left_title_label, &style_label_title, 0);

  right_title_label = lv_label_create(main_scr);
  lv_label_set_text(right_title_label, " ");
  lv_obj_set_pos(right_title_label, 612, 30);
  lv_obj_add_style(right_title_label, &style_label_title, 0);

  //Cruise Control Status Icon
  cruise_control_img = lv_image_create(main_scr);
  lv_image_set_src(cruise_control_img, &CruiseControl);
  lv_obj_set_pos(cruise_control_img, 870, 17);

  //Traction Control Status Icon
  tcs_img = lv_image_create(main_scr);
  lv_image_set_src(tcs_img, &tcs);
  lv_obj_set_pos(tcs_img, 820, 17);

  //Launch Control Status Icon
  launch_img = lv_image_create(main_scr);
  lv_image_set_src(launch_img, &flag);
  lv_obj_set_pos(launch_img, 762, 19);

  //Two Step Status Icon
  two_step_img = lv_image_create(main_scr);
  lv_image_set_src(two_step_img, &TwoStep);
  lv_obj_set_pos(two_step_img, 282, 22);

  //Exhaust Bypass Status Icon
  exhaust_bypass_img = lv_image_create(main_scr);
  lv_image_set_src(exhaust_bypass_img, &ExhaustBypass);
  lv_obj_set_pos(exhaust_bypass_img, 234, 17);

  //Peak Recall Status Icon
  peak_recall_img = lv_image_create(main_scr);
  lv_image_set_src(peak_recall_img, &PeakRecall);
  lv_obj_set_pos(peak_recall_img, 182, 16);

  // Value labels
  left_label_value = lv_label_create(main_scr);
  lv_label_set_text_static(left_label_value, "   0");
  lv_obj_set_pos(left_label_value, 125, 110);
  lv_obj_add_style(left_label_value, &style_label_value, 0);

  right_label_value = lv_label_create(main_scr);
  lv_label_set_text_static(right_label_value, "   0");
  lv_obj_set_pos(right_label_value, 715, 110);
  lv_obj_add_style(right_label_value, &style_label_value, 0);

  odometer_label = lv_label_create(main_scr);
  lv_label_set_text_static(odometer_label, "Miles");
  lv_obj_set_pos(odometer_label, 210, 205);
  lv_obj_add_style(odometer_label, &style_label_title, 0);

  odometer_value = lv_label_create(main_scr);
  lv_label_set_text(odometer_value, "00000.0");
  lv_obj_set_pos(odometer_value, 80, 205);
  lv_obj_add_style(odometer_value, &style_label_title, 0);

  // Logging Status Icon: a red ring and dot, a little taller than the odometer's digits (y 207-226) and centered on them
  logging_icon = lv_obj_create(main_scr);
  lv_obj_remove_style_all(logging_icon);
  lv_obj_set_size(logging_icon, 24, 24);
  lv_obj_set_pos(logging_icon, 30, 205);
  lv_obj_set_style_radius(logging_icon, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(logging_icon, 2, 0);
  lv_obj_set_style_border_color(logging_icon, lv_color_make(240, 24, 24), 0);
  lv_obj_set_style_border_opa(logging_icon, LV_OPA_COVER, 0);
  lv_obj_t *dot = lv_obj_create(logging_icon);
  lv_obj_remove_style_all(dot);
  lv_obj_set_size(dot, 12, 12);
  lv_obj_center(dot);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_make(240, 24, 24), 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

  trip_label = lv_label_create(main_scr);
  lv_label_set_text_static(trip_label, "Trip 1");
  lv_obj_set_pos(trip_label, 682, 205);
  lv_obj_add_style(trip_label, &style_label_title, 0);

  trip_value = lv_label_create(main_scr);
  lv_label_set_text(trip_value, "00000.0");
  lv_obj_set_pos(trip_value, 782, 205);
  lv_obj_add_style(trip_value, &style_label_title, 0);

  // Wi-Fi logo, left of the trip, under the right title. Hidden until the Wi-Fi is on
  wifi_icon = lv_label_create(main_scr);
  lv_label_set_text_static(wifi_icon, LV_SYMBOL_WIFI);
  lv_obj_set_pos(wifi_icon, 612, 203);
  lv_obj_set_style_text_font(wifi_icon, &lv_font_montserrat_28, 0);
  lv_obj_set_style_text_color(wifi_icon, lv_color_make(255, 255, 255), 0);
  lv_obj_add_flag(wifi_icon, LV_OBJ_FLAG_HIDDEN);

  // ECU Warning labels - between the data value (y=110) and odometer/trip (y=205)
  warning_label_left = lv_label_create(main_scr);
  lv_label_set_text(warning_label_left, "");
  lv_obj_set_pos(warning_label_left, 0, 160);
  lv_obj_set_width(warning_label_left, 348);
  lv_obj_add_style(warning_label_left, &style_label_warning, 0);
  lv_obj_add_flag(warning_label_left, LV_OBJ_FLAG_HIDDEN);

  warning_label_right = lv_label_create(main_scr);
  lv_label_set_text(warning_label_right, "");
  lv_obj_set_pos(warning_label_right, 582, 160);
  lv_obj_set_width(warning_label_right, 348);
  lv_obj_add_style(warning_label_right, &style_label_warning, 0);
  lv_obj_add_flag(warning_label_right, LV_OBJ_FLAG_HIDDEN);
  
  // Add callback for when main screen is loaded
  lv_obj_add_event_cb(main_scr, main_scr_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
}

// Set the gauge titles for a new screen. Its values and colors: update_display_from_can_data(), before LVGL draws
void update_screen_labels(const char *left_title, const char *right_title) {
  lv_label_set_text_static(left_title_label, left_title);
  lv_label_set_text_static(right_title_label, right_title);
}

// Replace one gauge's title (right = right-hand gauge). LVGL copies the text.
void set_gauge_title(bool right, const char *title) {
  lv_label_set_text(right ? right_title_label : left_title_label, title);
}

// build the screens
void screens_init(void) {
  init_styles();  // Initialize reusable styles first
  main_scr_init();
  boot_scr1_init();
  lv_screen_load(boot_scr1);
}
