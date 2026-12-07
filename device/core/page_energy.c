/* The energy page: the layout of Home Assistant's energy distribution card.
 * Solar, grid, battery and home are joined by lines; a dot travels along each
 * line that is carrying power. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "widgets.h"

#define NODE_RADIUS 46
#define COLOR_SOLAR lv_color_hex(0xff9800)
#define COLOR_GRID lv_color_hex(0x5b9bd5)
#define COLOR_BATTERY lv_color_hex(0xf06292)
#define COLOR_LINE lv_color_hex(0x3a4654)

typedef enum { NODE_SOLAR, NODE_GRID, NODE_HOME, NODE_BATTERY, NODE_COUNT } node_t;
typedef enum {
    FLOW_SOLAR_HOME,
    FLOW_SOLAR_GRID,
    FLOW_GRID_HOME,
    FLOW_SOLAR_BATTERY,
    FLOW_BATTERY_HOME,
    FLOW_COUNT
} flow_t;

static const struct {
    node_t from, to;
} FLOWS[FLOW_COUNT] = {
    [FLOW_SOLAR_HOME] = {NODE_SOLAR, NODE_HOME},       [FLOW_SOLAR_GRID] = {NODE_SOLAR, NODE_GRID},
    [FLOW_GRID_HOME] = {NODE_GRID, NODE_HOME},         [FLOW_SOLAR_BATTERY] = {NODE_SOLAR, NODE_BATTERY},
    [FLOW_BATTERY_HOME] = {NODE_BATTERY, NODE_HOME},
};

static struct {
    bool available, has_solar, has_battery, has_export;
    double import_kwh, export_kwh, solar_kwh, battery_in_kwh, battery_out_kwh, consumption_kwh;
} today;

/* Gas and water: meters that stand apart from the electricity flow. */
typedef struct {
    bool present;
    double value;
    char unit[12];
} meter_t;
static meter_t gas, water;

#define COLOR_GAS lv_color_hex(0xb388ff)
#define COLOR_WATER lv_color_hex(0x26c6da)

static struct {
    bool available;
    double grid_w, solar_w, battery_w, home_w;
} live;

static lv_obj_t *root;
static lv_timer_t *flow_timer;
static lv_point_precise_t line_points[FLOW_COUNT][2];
static lv_obj_t *dots[FLOW_COUNT];
static int phase[FLOW_COUNT];
static lv_point_t centres[NODE_COUNT];

static lv_color_t node_color(node_t node)
{
    switch (node) {
    case NODE_SOLAR:
        return COLOR_SOLAR;
    case NODE_GRID:
        return COLOR_GRID;
    case NODE_BATTERY:
        return COLOR_BATTERY;
    default:
        return UI_COLOR_ACCENT;
    }
}

static bool node_shown(node_t node)
{
    return (node != NODE_SOLAR || today.has_solar) && (node != NODE_BATTERY || today.has_battery);
}

/* A line carries power now if live power says so; without live power, if
 * that route was used at all today. */
static bool flow_active(flow_t flow)
{
    bool use_live = live.available;
    switch (flow) {
    case FLOW_SOLAR_HOME:
        return use_live ? live.solar_w > 10 : today.solar_kwh > 0;
    case FLOW_SOLAR_GRID:
        return use_live ? live.grid_w < -10 : today.export_kwh > 0;
    case FLOW_GRID_HOME:
        return use_live ? live.grid_w > 10 : today.import_kwh > 0;
    case FLOW_SOLAR_BATTERY:
        return use_live ? live.battery_w < -10 : today.battery_in_kwh > 0;
    case FLOW_BATTERY_HOME:
        return use_live ? live.battery_w > 10 : today.battery_out_kwh > 0;
    default:
        return false;
    }
}

static void format_power(char *dest, size_t size, double watts)
{
    if (isnan(watts)) {
        snprintf(dest, size, "--");
    } else if (fabs(watts) >= 1000) {
        snprintf(dest, size, "%.1f kW", fabs(watts) / 1000);
    } else {
        snprintf(dest, size, "%.0f W", fabs(watts));
    }
}

static void build_node(node_t node, const char *symbol, const char *line1, const char *line2)
{
    lv_point_t centre = centres[node];
    lv_obj_t *circle = ui_box(root, centre.x - NODE_RADIUS, centre.y - NODE_RADIUS, 2 * NODE_RADIUS,
                              2 * NODE_RADIUS);
    lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(circle, 3, 0);
    lv_obj_set_style_border_color(circle, node_color(node), 0);
    lv_obj_set_style_bg_color(circle, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);

    if (symbol != NULL) {
        lv_obj_align(ui_label(circle, symbol, &lv_font_montserrat_20, node_color(node)),
                     LV_ALIGN_TOP_MID, 0, 12);
    } else {
        lv_obj_t *sun = ui_box(circle, 0, 0, 18, 18);
        lv_obj_set_style_radius(sun, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(sun, COLOR_SOLAR, 0);
        lv_obj_set_style_bg_opa(sun, LV_OPA_COVER, 0);
        lv_obj_align(sun, LV_ALIGN_TOP_MID, 0, 14);
    }
    if (line2 != NULL) {
        lv_obj_align(ui_label(circle, line1, &lv_font_montserrat_14, UI_COLOR_TEXT), LV_ALIGN_CENTER,
                     0, 8);
        lv_obj_align(ui_label(circle, line2, &lv_font_montserrat_14, UI_COLOR_TEXT), LV_ALIGN_CENTER,
                     0, 26);
    } else {
        lv_obj_align(ui_label(circle, line1, &lv_font_montserrat_16, UI_COLOR_TEXT), LV_ALIGN_CENTER,
                     0, 14);
    }
}

static void build_flow(flow_t flow)
{
    dots[flow] = NULL;
    node_t from = FLOWS[flow].from, to = FLOWS[flow].to;
    if (!node_shown(from) || !node_shown(to)) {
        return;
    }
    double dx = centres[to].x - centres[from].x, dy = centres[to].y - centres[from].y;
    double length = sqrt(dx * dx + dy * dy);
    double ux = dx / length, uy = dy / length;
    line_points[flow][0].x = (lv_value_precise_t)(centres[from].x + ux * NODE_RADIUS);
    line_points[flow][0].y = (lv_value_precise_t)(centres[from].y + uy * NODE_RADIUS);
    line_points[flow][1].x = (lv_value_precise_t)(centres[to].x - ux * NODE_RADIUS);
    line_points[flow][1].y = (lv_value_precise_t)(centres[to].y - uy * NODE_RADIUS);

    bool active = flow_active(flow);
    lv_obj_t *line = lv_line_create(root);
    lv_line_set_points(line, line_points[flow], 2);
    lv_obj_set_style_line_width(line, 3, 0);
    lv_obj_set_style_line_color(line, active ? node_color(from) : COLOR_LINE, 0);
    lv_obj_set_style_line_opa(line, active ? LV_OPA_60 : LV_OPA_COVER, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    if (active) {
        lv_obj_t *dot = ui_box(root, 0, 0, 12, 12);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, node_color(from), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        dots[flow] = dot;
    }
}

static void place_dots(void)
{
    for (int i = 0; i < FLOW_COUNT; i++) {
        if (dots[i] == NULL) {
            continue;
        }
        double t = phase[i] / 100.0;
        double x = line_points[i][0].x + (line_points[i][1].x - line_points[i][0].x) * t;
        double y = line_points[i][0].y + (line_points[i][1].y - line_points[i][0].y) * t;
        lv_obj_set_pos(dots[i], (int)x - 6, (int)y - 6);
    }
}

static void animate_flows(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    for (int i = 0; i < FLOW_COUNT; i++) {
        phase[i] = (phase[i] + 2) % 100;
    }
    if (root != NULL) {
        place_dots();
    }
}

static int summary_row(lv_obj_t *card, int y, const char *name, const char *value, lv_color_t color)
{
    lv_obj_t *marker = ui_box(card, 0, y + 6, 8, 8);
    lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(marker, color, 0);
    lv_obj_set_style_bg_opa(marker, LV_OPA_COVER, 0);
    lv_obj_set_pos(ui_label(card, name, &lv_font_montserrat_14, UI_COLOR_MUTED), 16, y);
    lv_obj_align(ui_label(card, value, &lv_font_montserrat_16, UI_COLOR_TEXT), LV_ALIGN_TOP_RIGHT, 0,
                 y - 2);
    return y + 28;
}

/* A meter's total with its unit: energy to one decimal, cubic metres to two,
 * anything else whole. */
static void format_meter(char *dest, size_t size, const meter_t *meter)
{
    int decimals = strcmp(meter->unit, "kWh") == 0 ? 1 : strcmp(meter->unit, "m3") == 0 ? 2 : 0;
    snprintf(dest, size, "%.*f %s", decimals, meter->value, meter->unit);
}

static void build_summary(int x, int width, int height)
{
    lv_obj_t *card = ui_box(root, x, 8, width, height - 8);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, UI_COLOR_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(card, 18, 0);
    char text[24];
    int y = 0;

    if (live.available) {
        lv_obj_set_pos(ui_label(card, tr(STR_NOW), &lv_font_montserrat_20, UI_COLOR_TEXT), 0, y);
        y += 36;
        format_power(text, sizeof(text), live.home_w);
        y = summary_row(card, y, tr(STR_HOME), text, UI_COLOR_ACCENT);
        if (today.has_solar) {
            format_power(text, sizeof(text), live.solar_w);
            y = summary_row(card, y, tr(STR_SOLAR), text, COLOR_SOLAR);
        }
        format_power(text, sizeof(text), live.grid_w);
        y = summary_row(card, y, tr(live.grid_w < 0 ? STR_EXPORTED : STR_GRID), text, COLOR_GRID);
        if (today.has_battery) {
            format_power(text, sizeof(text), live.battery_w);
            y = summary_row(card, y, tr(STR_BATTERY), text, COLOR_BATTERY);
        }
        y += 14;
    }
    lv_obj_set_pos(ui_label(card, tr(STR_TODAY), &lv_font_montserrat_20, UI_COLOR_TEXT), 0, y);
    y += 36;
    snprintf(text, sizeof(text), "%.1f kWh", today.consumption_kwh);
    y = summary_row(card, y, tr(STR_USED), text, UI_COLOR_ACCENT);
    if (today.has_solar) {
        snprintf(text, sizeof(text), "%.1f kWh", today.solar_kwh);
        y = summary_row(card, y, tr(STR_SOLAR), text, COLOR_SOLAR);
    }
    snprintf(text, sizeof(text), "%.1f kWh", today.import_kwh);
    y = summary_row(card, y, tr(STR_IMPORTED), text, COLOR_GRID);
    if (today.has_export) {
        snprintf(text, sizeof(text), "%.1f kWh", today.export_kwh);
        y = summary_row(card, y, tr(STR_EXPORTED), text, COLOR_GRID);
    }
    if (gas.present) {
        format_meter(text, sizeof(text), &gas);
        y = summary_row(card, y, tr(STR_GAS), text, COLOR_GAS);
    }
    if (water.present) {
        format_meter(text, sizeof(text), &water);
        summary_row(card, y, tr(STR_WATER), text, COLOR_WATER);
    }
}

static void rebuild(void)
{
    lv_obj_clean(root);
    memset(dots, 0, sizeof(dots));
    int width = lv_obj_get_width(root), height = lv_obj_get_height(root) - 24;
    if (!today.available) {
        lv_obj_t *hint = ui_label(root, tr(STR_NO_ENERGY), &lv_font_montserrat_20, UI_COLOR_MUTED);
        lv_obj_set_width(hint, width - 120);
        lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(hint);
        return;
    }
    int summary_width = width * 28 / 100;
    int diagram = width - summary_width - 48;
    int mid_x = 16 + diagram / 2, mid_y = 8 + (height - 8) / 2;
    centres[NODE_SOLAR] = (lv_point_t){mid_x, 8 + NODE_RADIUS + 4};
    centres[NODE_BATTERY] = (lv_point_t){mid_x, height - NODE_RADIUS - 4};
    centres[NODE_GRID] = (lv_point_t){16 + NODE_RADIUS + 24, mid_y};
    centres[NODE_HOME] = (lv_point_t){16 + diagram - NODE_RADIUS - 24, mid_y};

    for (int i = 0; i < FLOW_COUNT; i++) {
        build_flow((flow_t)i);
    }
    char line1[24], line2[24];
    if (today.has_solar) {
        snprintf(line1, sizeof(line1), "%.1f kWh", today.solar_kwh);
        build_node(NODE_SOLAR, NULL, line1, NULL);
    }
    snprintf(line1, sizeof(line1), LV_SYMBOL_RIGHT " %.1f", today.import_kwh);
    if (today.has_export) {
        snprintf(line2, sizeof(line2), LV_SYMBOL_LEFT " %.1f", today.export_kwh);
        build_node(NODE_GRID, LV_SYMBOL_CHARGE, line2, line1);
    } else {
        build_node(NODE_GRID, LV_SYMBOL_CHARGE, line1, NULL);
    }
    snprintf(line1, sizeof(line1), "%.1f kWh", today.consumption_kwh);
    build_node(NODE_HOME, LV_SYMBOL_HOME, line1, NULL);
    if (today.has_battery) {
        snprintf(line1, sizeof(line1), LV_SYMBOL_DOWN " %.1f", today.battery_in_kwh);
        snprintf(line2, sizeof(line2), LV_SYMBOL_UP " %.1f", today.battery_out_kwh);
        build_node(NODE_BATTERY, LV_SYMBOL_BATTERY_3, line1, line2);
    }
    build_summary(width - summary_width - 16, summary_width, height);
    place_dots();
}

void page_energy_create(lv_obj_t *tile)
{
    root = lv_obj_create(tile);
    lv_obj_remove_style_all(root);
    lv_obj_set_scrollable(root, false);
    lv_obj_set_size(root, lv_pct(100), lv_pct(100));
    lv_obj_update_layout(root);
    flow_timer = lv_timer_create(animate_flows, 50, NULL);
    rebuild();
}

void page_energy_destroy(void)
{
    if (flow_timer != NULL) {
        lv_timer_delete(flow_timer);
        flow_timer = NULL;
    }
    root = NULL;
    memset(dots, 0, sizeof(dots));
}

static double number_or(const cJSON *object, const char *name, double fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valuedouble : fallback;
}

static void read_meter(meter_t *meter, const cJSON *model, const char *name)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(model, name);
    const cJSON *value = cJSON_GetObjectItemCaseSensitive(item, "value");
    const cJSON *unit = cJSON_GetObjectItemCaseSensitive(item, "unit");
    meter->present = cJSON_IsNumber(value);
    meter->value = meter->present ? value->valuedouble : 0;
    /* The panel's font has no superscript three, so cubic units are written
     * with a plain digit. */
    size_t length = 0;
    for (const char *c = cJSON_IsString(unit) ? unit->valuestring : "";
         *c != '\0' && length < sizeof(meter->unit) - 1; c++) {
        if ((unsigned char)c[0] == 0xC2 && (unsigned char)c[1] == 0xB3) {
            meter->unit[length++] = '3';
            c++;
        } else {
            meter->unit[length++] = *c;
        }
    }
    meter->unit[length] = '\0';
}

void page_energy_set_today(const cJSON *model)
{
    today.available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "available"));
    today.has_solar = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "has_solar"));
    today.has_battery = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "has_battery"));
    today.has_export = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "has_export"));
    today.import_kwh = number_or(model, "import_kwh", 0);
    today.export_kwh = number_or(model, "export_kwh", 0);
    today.solar_kwh = number_or(model, "solar_kwh", 0);
    today.battery_in_kwh = number_or(model, "battery_in_kwh", 0);
    today.battery_out_kwh = number_or(model, "battery_out_kwh", 0);
    today.consumption_kwh = number_or(model, "consumption_kwh", 0);
    read_meter(&gas, model, "gas");
    read_meter(&water, model, "water");
    ui_set_page_empty("energy", !today.available);
    if (root != NULL) {
        rebuild();
    }
}

void page_energy_set_live(const cJSON *model)
{
    live.available = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(model, "available"));
    live.grid_w = number_or(model, "grid_w", NAN);
    live.solar_w = number_or(model, "solar_w", NAN);
    live.battery_w = number_or(model, "battery_w", NAN);
    live.home_w = number_or(model, "home_w", NAN);
    if (root != NULL) {
        rebuild();
    }
}

bool page_energy_summary(double *used, double *solar, double *grid, double *battery)
{
    if (!today.available) {
        return false;
    }
    *used = today.consumption_kwh;
    *solar = today.has_solar ? today.solar_kwh : NAN;
    *grid = today.import_kwh;
    *battery = today.has_battery ? today.battery_out_kwh : NAN;
    return true;
}
