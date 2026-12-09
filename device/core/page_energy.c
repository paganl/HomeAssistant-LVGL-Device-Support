/* The energy page: the layout of Home Assistant's energy distribution card,
 * three columns by three rows.
 *
 *              solar     gas
 *     grid               home
 *              battery   water
 *
 * Each circle shows today's energy and, where it is known, the power now.
 * The sources are joined by lines that curve round the middle; a line that
 * is carrying something is drawn in its source's colour, with a dot
 * travelling along it. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "icons.h"
#include "widgets.h"

#define NODE_RADIUS 54
#define METER_RADIUS 40 /* gas and water are smaller: they stand to one side */
#define PATH_POINTS 14
#define BEND 44          /* the radius of the bend in a curved line */
#define LANE 16         /* how far apart two lines leave the same node */
#define COLOR_SOLAR lv_color_hex(0xff9800)
#define COLOR_GRID lv_color_hex(0x5b9bd5)
#define COLOR_BATTERY lv_color_hex(0xf06292)
#define COLOR_LINE lv_color_hex(0x3a4654)

typedef enum {
    NODE_SOLAR,
    NODE_GRID,
    NODE_HOME,
    NODE_BATTERY,
    NODE_GAS,
    NODE_WATER,
    NODE_COUNT
} node_t;
typedef enum {
    FLOW_SOLAR_HOME,
    FLOW_SOLAR_GRID,
    FLOW_GRID_HOME,
    FLOW_SOLAR_BATTERY,
    FLOW_BATTERY_HOME,
    FLOW_BATTERY_GRID,
    FLOW_GAS_HOME,
    FLOW_WATER_HOME,
    FLOW_COUNT
} flow_t;

static const struct {
    node_t from, to;
} FLOWS[FLOW_COUNT] = {
    [FLOW_SOLAR_HOME] = {NODE_SOLAR, NODE_HOME},       [FLOW_SOLAR_GRID] = {NODE_SOLAR, NODE_GRID},
    [FLOW_GRID_HOME] = {NODE_GRID, NODE_HOME},         [FLOW_SOLAR_BATTERY] = {NODE_SOLAR, NODE_BATTERY},
    [FLOW_BATTERY_HOME] = {NODE_BATTERY, NODE_HOME},   [FLOW_BATTERY_GRID] = {NODE_BATTERY, NODE_GRID},
    [FLOW_GAS_HOME] = {NODE_GAS, NODE_HOME},
    [FLOW_WATER_HOME] = {NODE_WATER, NODE_HOME},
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
/* The size of the circles: smaller on a narrow screen, so that three fit
 * across it. */
static int node_radius = NODE_RADIUS, meter_radius = METER_RADIUS;
static lv_timer_t *flow_timer;
static lv_point_precise_t line_points[FLOW_COUNT][PATH_POINTS];
static int line_count[FLOW_COUNT];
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
    case NODE_GAS:
        return COLOR_GAS;
    case NODE_WATER:
        return COLOR_WATER;
    default:
        return UI_COLOR_ACCENT;
    }
}

static bool node_shown(node_t node)
{
    switch (node) {
    case NODE_SOLAR:
        return today.has_solar;
    case NODE_BATTERY:
        return today.has_battery;
    case NODE_GAS:
        return gas.present;
    case NODE_WATER:
        return water.present;
    default:
        return true;
    }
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
    case FLOW_BATTERY_GRID:
        /* The battery feeds the grid only when it is discharging while
         * power is going out and the sun is not the one supplying it. */
        return use_live && live.battery_w > 10 && live.grid_w < -10 && !(live.solar_w > 10);
    case FLOW_GAS_HOME:
        return gas.value > 0;
    case FLOW_WATER_HOME:
        return water.value > 0;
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

static int radius(node_t node)
{
    return node == NODE_GAS || node == NODE_WATER ? meter_radius : node_radius;
}

/* A circle with its icon, today's figure, and the power now in larger type. */
static void build_node(node_t node, const char *icon, const char *figure, const char *power)
{
    lv_point_t centre = centres[node];
    int r = radius(node);
    lv_obj_t *circle = ui_box(root, centre.x - r, centre.y - r, 2 * r, 2 * r);
    lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(circle, 3, 0);
    lv_obj_set_style_border_color(circle, node == NODE_HOME ? COLOR_LINE : node_color(node), 0);
    lv_obj_set_style_bg_color(circle, UI_COLOR_BG, 0);
    lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);

    bool small = r == meter_radius;
    /* In the smaller circles of a narrow screen the lines stand closer. */
    const int tight = node_radius < NODE_RADIUS ? 4 : 0;
    lv_obj_align(ui_label(circle, icon, small ? &font_icons_20 : &font_icons_32, node_color(node)),
                 LV_ALIGN_TOP_MID, 0, small ? 12 : power != NULL ? 8 - tight : 16);
    if (power != NULL) {
        lv_obj_align(ui_label(circle, figure, &lv_font_montserrat_14, lv_color_hex(0xb8c7d9)),
                     LV_ALIGN_CENTER, 0, 6 - tight);
        lv_obj_align(ui_label(circle, power, &lv_font_montserrat_16, UI_COLOR_TEXT), LV_ALIGN_CENTER,
                     0, 26 - tight - tight / 2);
    } else {
        lv_obj_align(ui_label(circle, figure, small ? &lv_font_montserrat_14 : &lv_font_montserrat_16,
                              UI_COLOR_TEXT),
                     LV_ALIGN_CENTER, 0, small ? 12 : 20);
    }
}

/* Round the home, how today's energy was made up: a share of the ring for
 * the sun, the grid and the battery. */
static void build_home_ring(void)
{
    double solar = today.solar_kwh - today.export_kwh - today.battery_in_kwh;
    double shares[3] = {solar > 0 ? solar : 0, today.import_kwh, today.battery_out_kwh};
    lv_color_t colors[3] = {COLOR_SOLAR, COLOR_GRID, COLOR_BATTERY};
    double total = shares[0] + shares[1] + shares[2];
    if (total <= 0) {
        return;
    }
    lv_point_t centre = centres[NODE_HOME];
    int size = 2 * node_radius + 10;
    double from = 270; /* start at the top */
    for (int i = 0; i < 3; i++) {
        double sweep = 360 * shares[i] / total;
        if (sweep < 1) {
            continue;
        }
        lv_obj_t *arc = lv_arc_create(root);
        lv_obj_set_size(arc, size, size);
        lv_obj_set_pos(arc, centre.x - size / 2, centre.y - size / 2);
        lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
        lv_obj_set_clickable(arc, false);
        lv_arc_set_bg_angles(arc, 0, 360);
        lv_arc_set_rotation(arc, (int)lround(from) % 360);
        /* A small gap between one share and the next. */
        lv_arc_set_angles(arc, 0, (int)lround(sweep) > 4 ? (int)lround(sweep) - 3 : 1);
        lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, colors[i], LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
        from += sweep;
    }
}

/* The route of each line. Straight lines run between the facing edges of two
 * circles. A curved line leaves the top or bottom circle downwards or
 * upwards, a little to one side, and bends into the side of the left or
 * right circle, so that the lines do not cross in the middle. */
static void route(flow_t flow)
{
    node_t from = FLOWS[flow].from, to = FLOWS[flow].to;
    lv_point_t a = centres[from], b = centres[to];
    lv_point_precise_t *points = line_points[flow];
    bool curved = a.x != b.x && a.y != b.y;
    if (!curved) {
        double dx = b.x - a.x, dy = b.y - a.y;
        double length = sqrt(dx * dx + dy * dy);
        points[0].x = (lv_value_precise_t)(a.x + dx / length * radius(from));
        points[0].y = (lv_value_precise_t)(a.y + dy / length * radius(from));
        points[1].x = (lv_value_precise_t)(b.x - dx / length * radius(to));
        points[1].y = (lv_value_precise_t)(b.y - dy / length * radius(to));
        line_count[flow] = 2;
        return;
    }
    /* "from" is above or below the middle row; "to" is to its left or right. */
    int side = b.x > a.x ? 1 : -1, down = b.y > a.y ? 1 : -1;
    double start_x = a.x + side * LANE, start_y = a.y + down * (radius(from) - 3);
    double end_x = b.x - side * (radius(to) - 3), end_y = b.y - down * LANE;
    /* Straight down (or up), a quarter turn, then straight across. */
    double turn_x = start_x + side * BEND, turn_y = end_y - down * BEND;
    points[0].x = (lv_value_precise_t)start_x;
    points[0].y = (lv_value_precise_t)start_y;
    for (int i = 1; i < PATH_POINTS - 1; i++) {
        double angle = (i - 1) * (3.14159265358979 / 2) / (PATH_POINTS - 3);
        points[i].x = (lv_value_precise_t)(turn_x - side * BEND * cos(angle));
        points[i].y = (lv_value_precise_t)(turn_y + down * BEND * sin(angle));
    }
    points[PATH_POINTS - 1].x = (lv_value_precise_t)end_x;
    points[PATH_POINTS - 1].y = (lv_value_precise_t)end_y;
    line_count[flow] = PATH_POINTS;
}

static void build_flow(flow_t flow)
{
    dots[flow] = NULL;
    node_t from = FLOWS[flow].from, to = FLOWS[flow].to;
    if (!node_shown(from) || !node_shown(to)) {
        return;
    }
    route(flow);
    bool active = flow_active(flow);
    lv_obj_t *line = lv_line_create(root);
    lv_line_set_points(line, line_points[flow], line_count[flow]);
    lv_obj_set_style_line_width(line, active ? 5 : 3, 0);
    lv_obj_set_style_line_color(line, active ? node_color(from) : COLOR_LINE, 0);
    lv_obj_set_style_line_opa(line, active ? LV_OPA_70 : LV_OPA_COVER, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    if (active) {
        lv_obj_t *dot = ui_box(root, 0, 0, 12, 12);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, 3, 0);
        lv_obj_set_style_border_color(dot, node_color(from), 0);
        dots[flow] = dot;
    }
}

/* Put each dot the same fraction of the way along its line. */
static void place_dots(void)
{
    for (int i = 0; i < FLOW_COUNT; i++) {
        if (dots[i] == NULL) {
            continue;
        }
        const lv_point_precise_t *points = line_points[i];
        double total = 0;
        for (int k = 1; k < line_count[i]; k++) {
            total += hypot(points[k].x - points[k - 1].x, points[k].y - points[k - 1].y);
        }
        double want = total * phase[i] / 100.0, x = points[0].x, y = points[0].y;
        for (int k = 1; k < line_count[i]; k++) {
            double step = hypot(points[k].x - points[k - 1].x, points[k].y - points[k - 1].y);
            if (want <= step || k == line_count[i] - 1) {
                double part = step > 0 ? fmin(want / step, 1.0) : 0;
                x = points[k - 1].x + (points[k].x - points[k - 1].x) * part;
                y = points[k - 1].y + (points[k].y - points[k - 1].y) * part;
                break;
            }
            want -= step;
        }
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
    /* A narrow screen, such as a 320 x 480 ESP32 panel, gives the whole page
     * to the diagram: its circles already carry today's figures and the
     * power now, which is all the summary beside it would repeat. */
    const bool small = width < 480;
    int summary_width = small ? 0 : width * 28 / 100;
    int diagram = small ? width - 32 : width - summary_width - 48;
    const int edge = small ? 2 : 8;
    node_radius = small ? 46 : NODE_RADIUS;
    meter_radius = small ? 36 : METER_RADIUS;
    /* Three columns and three rows, as on Home Assistant's card. */
    int left = 16 + node_radius + edge, right = 16 + diagram - node_radius - edge;
    int centre = (left + right) / 2;
    int top = 8 + node_radius + 2, bottom = height - node_radius - 2, middle = (top + bottom) / 2;
    centres[NODE_SOLAR] = (lv_point_t){centre, top};
    centres[NODE_GRID] = (lv_point_t){left, middle};
    centres[NODE_HOME] = (lv_point_t){right, middle};
    centres[NODE_BATTERY] = (lv_point_t){centre, bottom};
    centres[NODE_GAS] = (lv_point_t){right, 8 + meter_radius + 2};
    centres[NODE_WATER] = (lv_point_t){right, height - meter_radius - 2};

    for (int i = 0; i < FLOW_COUNT; i++) {
        build_flow((flow_t)i);
    }
    char figure[32], power[24];
    bool now = live.available;
    if (today.has_solar) {
        snprintf(figure, sizeof(figure), "%.1f kWh", today.solar_kwh);
        format_power(power, sizeof(power), live.solar_w);
        build_node(NODE_SOLAR, ICON_SOLAR, figure, now ? power : NULL);
    }
    if (today.has_export) {
        snprintf(figure, sizeof(figure), LV_SYMBOL_RIGHT "%.1f " LV_SYMBOL_LEFT "%.1f",
                 today.import_kwh, today.export_kwh);
    } else {
        snprintf(figure, sizeof(figure), "%.1f kWh", today.import_kwh);
    }
    /* The arrow says which way the grid is going now: in, or out. */
    if (!isnan(live.grid_w) && fabs(live.grid_w) >= 10) {
        char amount[16];
        format_power(amount, sizeof(amount), live.grid_w);
        snprintf(power, sizeof(power), "%s %s", live.grid_w < 0 ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT,
                 amount);
    } else {
        format_power(power, sizeof(power), live.grid_w);
    }
    build_node(NODE_GRID, ICON_GRID, figure, now ? power : NULL);
    snprintf(figure, sizeof(figure), "%.1f kWh", today.consumption_kwh);
    format_power(power, sizeof(power), live.home_w);
    build_node(NODE_HOME, ICON_HOME, figure, now ? power : NULL);
    build_home_ring();
    if (today.has_battery) {
        snprintf(figure, sizeof(figure), LV_SYMBOL_DOWN "%.1f " LV_SYMBOL_UP "%.1f",
                 today.battery_in_kwh, today.battery_out_kwh);
        if (!isnan(live.battery_w) && fabs(live.battery_w) >= 10) {
            char amount[16];
            format_power(amount, sizeof(amount), live.battery_w);
            snprintf(power, sizeof(power), "%s %s",
                     live.battery_w < 0 ? LV_SYMBOL_DOWN : LV_SYMBOL_UP, amount);
        } else {
            format_power(power, sizeof(power), live.battery_w);
        }
        build_node(NODE_BATTERY, ICON_BATTERY, figure, now ? power : NULL);
    }
    if (gas.present) {
        format_meter(figure, sizeof(figure), &gas);
        build_node(NODE_GAS, ICON_GAS, figure, NULL);
    }
    if (water.present) {
        format_meter(figure, sizeof(figure), &water);
        build_node(NODE_WATER, ICON_WATER, figure, NULL);
    }
    if (!small) {
        build_summary(width - summary_width - 16, summary_width, height);
    }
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

bool page_energy_water(char *dest, size_t size)
{
    if (!today.available || !water.present) {
        return false;
    }
    format_meter(dest, size, &water);
    return true;
}
