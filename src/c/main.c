// Space Trader - a menu-driven trading game for Pebble.
// Buy low, sell high across 8 star systems in 100 days. Pay off the loan shark,
// upgrade your ship, survive pirates.
#include <pebble.h>

#define NG 8              // trade goods
#define NS 8              // star systems
#define MAX_DAY 100
#define START_CASH 1500
#define START_DEBT 2000
#define DEBT_MAX 5000
#define KEY_GAME 1
#define KEY_BEST 2
#define KEY_MKT 3
#define KEY_SEEN 4
#define SAVE_VER 3
#define DEBT_RATE 2       // % interest per day on the loan
#define TRADE_IN 70       // % of a ship's price you get when trading it in
#define FP 8              // market prices are stored in 1/8 credit
#define IMPACT 2          // % a price moves per unit bought (up) or sold (down)
#define GRAD 7            // % of base price added per distance unit away from a good's home system
#define ARMS 7            // contraband in law-abiding systems
#define BIT(i) (1u << (i))
#define T_LEN 28
#define S_LEN 44

// ---------------------------------------------------------------- static data
static const char *const GOOD_NAME[NG] = {"Food", "Water", "Ore", "Metals", "Medicine", "Machinery", "Luxuries", "Arms"};
static const char *const GOOD_ABBR[NG] = {"Fo", "Wa", "Or", "Me", "Md", "Ma", "Lx", "Ar"};
static const int16_t GOOD_BASE[NG] = {30, 20, 60, 110, 200, 350, 600, 450};

typedef struct {
  const char *name;
  uint8_t x, y;
  uint8_t danger;        // 1..4, pirate activity
  uint8_t law;           // 1 = Arms are contraband here
} Sys;

static const Sys SYS[NS] = {
  {"Sol Haven",    10, 10, 1, 1},
  {"Agri Prime",    4, 14, 1, 1},
  {"Ironforge",    16, 12, 2, 0},
  {"Vega Station", 15,  3, 2, 1},
  {"Kepler Dock",   3,  4, 2, 0},
  {"Hades Rim",    19, 18, 4, 0},
  {"Frost Colony",  2, 19, 3, 0},
  {"Oasis Port",   10, 19, 1, 1},
};
// Each good is cheapest at its home system and dearer the farther you carry it.
static const uint8_t HOME[NG] = {1, 7, 6, 2, 4, 0, 3, 5};
static const char *const STARS[5] = {"", "!", "!!", "!!!", "!!!!"};

typedef struct {
  const char *name;
  uint8_t hold, fuel, gun, shield, eff, flee;   // cargo, tank, weapon power, shield points, fuel use %, escape %
  int16_t hull, price;
} Ship;
#define NSHIP 5
static const Ship SHIPS[NSHIP] = {
  {"Skiff",     20, 15,  0,  0, 100, 35,  80,     0},
  {"Courier",   20, 22, 12, 20,  80, 60, 100,  3000},
  {"Hauler",    50, 20,  0, 20, 100, 25, 120,  4500},
  {"Corvette",  30, 22, 40, 60,  90, 45, 160,  9000},
  {"Freighter", 90, 26, 25, 80, 100, 20, 250, 22000},
};

// ---------------------------------------------------------------- game state
typedef struct {
  uint8_t ver, loc, day;
  uint8_t ev_sys, ev_good, ev_until;
  uint16_t ev_pct;          // 0 = no event, >100 shortage, <100 glut
  uint8_t ship;
  uint8_t seen_day[NS];     // day each system market was last seen
  int16_t hull, fuel, shield;
  int32_t cash, debt, bank;
  uint8_t qty[NG];
  uint16_t avg[NG];         // average price paid per unit
  uint32_t rng;
} Game;

static Game g;
static int16_t mkt[NS][NG];    // true market prices (1/FP credit), persist between visits
static int16_t seen[NS][NG];   // what the player last saw
static char s_log[260];     // event text for the current trip
static char s_msg[440];     // text shown in the message window
static bool s_newev;

static uint32_t rnd(uint32_t n) {
  g.rng = g.rng * 1664525u + 1013904223u;
  return (g.rng >> 16) % n;
}

#define LOGF(...) do { size_t l_ = strlen(s_log); \
  if (l_ < sizeof(s_log) - 1) snprintf(s_log + l_, sizeof(s_log) - l_, __VA_ARGS__); } while (0)

static int hold_cap(void) { return SHIPS[g.ship].hold; }
static int max_fuel(void) { return SHIPS[g.ship].fuel; }
static int max_hull(void) { return SHIPS[g.ship].hull; }
static int max_shield(void) { return SHIPS[g.ship].shield; }
static int gun_power(void) { return SHIPS[g.ship].gun; }
static void damage(int d) {   // shields soak damage first, the rest hits the hull
  int s = d < g.shield ? d : g.shield;
  g.shield -= s;
  g.hull -= d - s;
}
static int hold_used(void) {
  int s = 0;
  for (int i = 0; i < NG; i++) s += g.qty[i];
  return s;
}
static int fuel_price(void) { return 6 + (g.loc * 3) % 5; }
static int repair_price(void) { return 4 + (g.loc * 2) % 4; }

static int dist(int a, int b) {
  int dx = abs((int)SYS[a].x - (int)SYS[b].x), dy = abs((int)SYS[a].y - (int)SYS[b].y);
  return (dx > dy ? dx : dy) + (dx > dy ? dy : dx) / 2;
}
static int hold_used(void);
static int fuel_need_base(int to) {
  int d = dist(g.loc, to) * SHIPS[g.ship].eff / 100;
  return d < 1 ? 1 : d;
}
static int fuel_need(int to) { return fuel_need_base(to) + hold_used() / 8; }   // a heavy hold burns more fuel
static int travel_days(int to) { return 2 + fuel_need(to) / 6; }

static int px_of(int sys, int16_t v) { (void)sys; return (v + FP / 2) / FP; }
static int px(int i) { return (mkt[g.loc][i] + FP / 2) / FP; }
static bool banned(int sys, int good) { return good == ARMS && SYS[sys].law; }

static int target(int sys, int i) {
  int pct = 65 + GRAD * dist(HOME[i], sys);
  if (g.ev_pct && g.ev_sys == sys && g.ev_good == i) pct = pct * g.ev_pct / 100;
  int p = GOOD_BASE[i] * FP * pct / 100;
  return p < 2 * FP ? 2 * FP : p;
}

static int32_t cargo_value(void) {   // what the hold would fetch if sold here, price impact included
  int32_t v = 0;
  for (int i = 0; i < NG; i++) {
    int m = mkt[g.loc][i];
    for (int k = 0; k < g.qty[i]; k++) {
      v += (m + FP / 2) / FP;
      m -= m * IMPACT / 100;
    }
  }
  return v;
}
static int32_t net_worth(void) { return g.cash + g.bank - g.debt + cargo_value() + SHIPS[g.ship].price * TRADE_IN / 100; }
static const char *rank_for(int32_t v) {
  if (v < 0) return "Bankrupt";
  if (v < 2000) return "Space Hobo";
  if (v < 8000) return "Peddler";
  if (v < 20000) return "Merchant";
  if (v < 50000) return "Trade Baron";
  return "Galactic Magnate";
}

static int do_buy(int i, int n) {
  int done = 0;
  while (done < n) {
    int p = px(i);
    if (p > g.cash || hold_used() >= hold_cap()) break;
    g.avg[i] = ((int32_t)g.avg[i] * g.qty[i] + p) / (g.qty[i] + 1);
    g.qty[i]++;
    g.cash -= p;
    int m = mkt[g.loc][i];
    m += m * IMPACT / 100;
    mkt[g.loc][i] = m > 30000 ? 30000 : m;
    done++;
  }
  return done;
}
static int do_sell(int i, int n) {
  int done = 0;
  while (done < n && g.qty[i] > 0) {
    g.cash += px(i);
    g.qty[i]--;
    int m = mkt[g.loc][i];
    m -= m * IMPACT / 100;
    mkt[g.loc][i] = m < 2 * FP ? 2 * FP : m;
    done++;
  }
  if (!g.qty[i]) g.avg[i] = 0;
  return done;
}

static void charge(int32_t a) {   // pay from cash; any shortfall goes on the loan
  if (g.cash >= a) g.cash -= a;
  else { g.debt += a - g.cash; g.cash = 0; }
}
static int wage(void) { return 2 + 4 * g.ship; }
static int dock_fee(void) { return 15 + hold_cap(); }

static void drift_markets(void) {   // prices relax toward their target and jitter a little
  for (int s = 0; s < NS; s++)
    for (int i = 0; i < NG; i++) {
      int p = mkt[s][i];
      p += (target(s, i) - p) / 8;
      p += ((int)rnd(7) - 3) * p / 100;
      mkt[s][i] = p < 2 * FP ? 2 * FP : p;
    }
}

static void make_event(void) {
  g.ev_sys = rnd(NS);
  g.ev_good = rnd(NG);
  g.ev_pct = rnd(2) ? 220 : 45;
  g.ev_until = g.day + 8 + rnd(7);
  mkt[g.ev_sys][g.ev_good] = target(g.ev_sys, g.ev_good);   // the news hits the market at once
  s_newev = true;
}

static void new_day(void) {
  g.day++;
  g.debt += g.debt * DEBT_RATE / 100;   // loan shark
  g.bank += g.bank * 3 / 1000;     // 0.3%/day savings
  charge(wage());
  if (g.ev_pct && g.day >= g.ev_until) g.ev_pct = 0;
  drift_markets();
  if (!g.ev_pct && rnd(100) < 14) make_event();
}

static void event_text(char *b, size_t n) {
  if (!g.ev_pct) {
    snprintf(b, n, "Markets calm.");
  } else {
    snprintf(b, n, "%s of %s at %s until day %d (%s prices).", g.ev_pct > 100 ? "Shortage" : "Glut",
             GOOD_NAME[g.ev_good], SYS[g.ev_sys].name, g.ev_until, g.ev_pct > 100 ? "high" : "low");
  }
}

static void new_game(void) {
  memset(&g, 0, sizeof(g));
  g.ver = SAVE_VER;
  g.rng = (uint32_t)time(NULL) * 2654435761u + 12345u;
  g.cash = START_CASH;
  g.debt = START_DEBT;
  g.hull = SHIPS[0].hull;
  g.fuel = SHIPS[0].fuel;
  g.loc = 0;
  for (int s2 = 0; s2 < NS; s2++)
    for (int i = 0; i < NG; i++) {
      mkt[s2][i] = target(s2, i) * (90 + (int)rnd(21)) / 100;
      seen[s2][i] = mkt[s2][i];     // starting charts
    }
}

static void remember(void) {
  memcpy(seen[g.loc], mkt[g.loc], sizeof(seen[0]));
  g.seen_day[g.loc] = g.day;
}
static void save_game(void) {
  remember();
  persist_write_data(KEY_GAME, &g, sizeof(g));
  persist_write_data(KEY_MKT, mkt, sizeof(mkt));
  persist_write_data(KEY_SEEN, seen, sizeof(seen));
}
static void load_game(void) {
  if (persist_exists(KEY_GAME) && persist_get_size(KEY_GAME) == (int)sizeof(g) &&
      persist_exists(KEY_MKT) && persist_get_size(KEY_MKT) == (int)sizeof(mkt) &&
      persist_exists(KEY_SEEN) && persist_get_size(KEY_SEEN) == (int)sizeof(seen)) {
    persist_read_data(KEY_GAME, &g, sizeof(g));
    persist_read_data(KEY_MKT, mkt, sizeof(mkt));
    persist_read_data(KEY_SEEN, seen, sizeof(seen));
    if (g.ver == SAVE_VER) return;
  }
  new_game();
}

// ---------------------------------------------------------------- UI plumbing
static void money(char *b, size_t n, int32_t v) {
  if (v < 0) snprintf(b, n, "-$%ld", (long)-v);
  else snprintf(b, n, "$%ld", (long)v);
}

#define GFONT(k) fonts_get_system_font(k)
#define COL_HDR PBL_IF_COLOR_ELSE(GColorOxfordBlue, GColorBlack)
#define COL_HL PBL_IF_COLOR_ELSE(GColorCobaltBlue, GColorBlack)

static void deferred_destroy(void *w) { window_destroy((Window *)w); }

// ---- message window (scrollable text) ----
static ScrollLayer *s_ms;
static TextLayer *s_mt;

static void msg_dismiss(ClickRecognizerRef r, void *c) { window_stack_pop(true); }
static void msg_cc(void *ctx) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 100, scroll_layer_scroll_up_click_handler);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 100, scroll_layer_scroll_down_click_handler);
  window_set_click_context(BUTTON_ID_UP, ctx);
  window_set_click_context(BUTTON_ID_DOWN, ctx);
  window_single_click_subscribe(BUTTON_ID_SELECT, msg_dismiss);
}
static void msg_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  GRect b = layer_get_bounds(root);
  s_ms = scroll_layer_create(b);
  s_mt = text_layer_create(GRect(4, 2, b.size.w - 8, 2000));
  text_layer_set_font(s_mt, GFONT(FONT_KEY_GOTHIC_18_BOLD));
  text_layer_set_text_color(s_mt, GColorWhite);
  text_layer_set_background_color(s_mt, GColorClear);
  text_layer_set_text(s_mt, s_msg);
  GSize sz = text_layer_get_content_size(s_mt);
  text_layer_set_size(s_mt, GSize(b.size.w - 8, sz.h + 6));
  scroll_layer_set_content_size(s_ms, GSize(b.size.w, sz.h + 12));
  scroll_layer_add_child(s_ms, text_layer_get_layer(s_mt));
  layer_add_child(root, scroll_layer_get_layer(s_ms));
  window_set_click_config_provider_with_context(w, msg_cc, s_ms);
}
static void msg_unload(Window *w) {
  text_layer_destroy(s_mt);
  scroll_layer_destroy(s_ms);
  app_timer_register(0, deferred_destroy, w);
}
static void show_msg(void) {   // shows s_msg
  Window *w = window_create();
  window_set_background_color(w, GColorBlack);
  window_set_window_handlers(w, (WindowHandlers){.load = msg_load, .unload = msg_unload});
  window_stack_push(w, true);
}
#define SHOW_MSGF(...) do { snprintf(s_msg, sizeof(s_msg), __VA_ARGS__); show_msg(); } while (0)

// ---- generic menu screen ----
#define HDR_SEP (PBL_DISPLAY_WIDTH >= 200 ? "  " : "\n")   // long headers take two lines on narrow screens
typedef struct Screen {
  void (*header)(char *b, size_t n);
  int (*count)(void);
  void (*row)(int i, char *t, char *s);       // fill title (T_LEN) / subtitle (S_LEN)
  bool (*select)(int i);                      // true => reload menu
} Screen;

typedef struct {
  const Screen *sc;
  MenuLayer *menu;
} SCtx;

static uint16_t sc_rows(MenuLayer *m, uint16_t sec, void *d) { return ((SCtx *)d)->sc->count(); }
static int16_t sc_hh(MenuLayer *m, uint16_t sec, void *d) {   // 16 px per header line
  char b[48] = "";
  ((SCtx *)d)->sc->header(b, sizeof(b));
  return strchr(b, '\n') ? 2 * MENU_CELL_BASIC_HEADER_HEIGHT : MENU_CELL_BASIC_HEADER_HEIGHT;
}
static void sc_hdraw(GContext *ctx, const Layer *cell, uint16_t sec, void *d) {
  char b[48] = "";
  ((SCtx *)d)->sc->header(b, sizeof(b));
  GRect r = layer_get_bounds(cell);
  graphics_context_set_fill_color(ctx, COL_HDR);
  graphics_fill_rect(ctx, r, 0, GCornerNone);
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorWhite, GColorWhite));
  graphics_draw_text(ctx, b, GFONT(FONT_KEY_GOTHIC_14_BOLD), GRect(3, -2, r.size.w - 6, r.size.h + 2),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
}
static void sc_rowdraw(GContext *ctx, const Layer *cell, MenuIndex *idx, void *d) {
  char t[T_LEN] = "", s[S_LEN] = "";
  ((SCtx *)d)->sc->row(idx->row, t, s);
  menu_cell_basic_draw(ctx, cell, t, s[0] ? s : NULL, NULL);
}
static void sc_select(MenuLayer *m, MenuIndex *idx, void *d) {
  SCtx *c = d;
  if (c->sc->select(idx->row)) menu_layer_reload_data(c->menu);
}
// the pirate screen ignores Back: the player has to choose an option
static const Screen ENC_SC;
static ClickConfigProvider s_menu_ccp;
static void no_click(ClickRecognizerRef r, void *ctx) {}
static void no_back_ccp(void *ctx) {
  s_menu_ccp(ctx);
  window_single_click_subscribe(BUTTON_ID_BACK, no_click);
}
static void sc_load(Window *w) {
  SCtx *c = window_get_user_data(w);
  Layer *root = window_get_root_layer(w);
  c->menu = menu_layer_create(layer_get_bounds(root));
  menu_layer_set_callbacks(c->menu, c, (MenuLayerCallbacks){
    .get_num_rows = sc_rows, .get_header_height = sc_hh, .draw_header = sc_hdraw,
    .draw_row = sc_rowdraw, .select_click = sc_select});
#ifdef PBL_COLOR
  menu_layer_set_normal_colors(c->menu, GColorBlack, GColorWhite);
  menu_layer_set_highlight_colors(c->menu, COL_HL, GColorWhite);
#endif
  menu_layer_set_click_config_onto_window(c->menu, w);
  if (c->sc == &ENC_SC) {
    s_menu_ccp = window_get_click_config_provider(w);
    window_set_click_config_provider_with_context(w, no_back_ccp, c->menu);
  }
  layer_add_child(root, menu_layer_get_layer(c->menu));
}
static void sc_appear(Window *w) {
  SCtx *c = window_get_user_data(w);
  if (c->menu) menu_layer_reload_data(c->menu);
  save_game();
}
static void sc_unload(Window *w) {
  SCtx *c = window_get_user_data(w);
  menu_layer_destroy(c->menu);
  free(c);
  app_timer_register(0, deferred_destroy, w);
}
static Window *push_screen(const Screen *sc) {
  SCtx *c = malloc(sizeof(SCtx));
  if (!c) return NULL;
  c->sc = sc;
  c->menu = NULL;
  Window *w = window_create();
  window_set_user_data(w, c);
  window_set_background_color(w, GColorBlack);
  window_set_window_handlers(w, (WindowHandlers){.load = sc_load, .appear = sc_appear, .unload = sc_unload});
  window_stack_push(w, true);
  return w;
}

// ---------------------------------------------------------------- trade window
static const int STEPS[4] = {1, 5, 10, 999};
static const char *const STEP_LBL[4] = {"x1", "x5", "x10", "MAX"};
static int s_tg, s_step;
static Layer *s_trade_layer;

static void trade_draw(Layer *l, GContext *ctx) {
  GRect b = layer_get_bounds(l);
  int w = b.size.w, h = b.size.h, cw = w - 36;
  char buf[48], m[16];
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  graphics_context_set_fill_color(ctx, COL_HDR);
  graphics_fill_rect(ctx, GRect(0, 0, w, 18), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  money(m, sizeof(m), g.cash);
  snprintf(buf, sizeof(buf), "%s  Hold %d/%d", m, hold_used(), hold_cap());
  graphics_draw_text(ctx, buf, GFONT(FONT_KEY_GOTHIC_14_BOLD), GRect(3, -2, w - 6, 20),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);

  int p = px(s_tg), pct = p * 100 / GOOD_BASE[s_tg] - 100;
  graphics_draw_text(ctx, GOOD_NAME[s_tg], GFONT(FONT_KEY_GOTHIC_24_BOLD), GRect(4, 20, cw, 28),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(pct <= -15 ? GColorGreen : pct >= 15 ? GColorRed : GColorYellow, GColorWhite));
  snprintf(buf, sizeof(buf), "$%d", p);
  graphics_draw_text(ctx, buf, GFONT(FONT_KEY_GOTHIC_28_BOLD), GRect(4, 46, cw, 34),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  graphics_context_set_text_color(ctx, GColorWhite);
  int y = 84;
  if (banned(g.loc, s_tg)) {
    graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorRed, GColorWhite));
    graphics_draw_text(ctx, "BANNED here", GFONT(FONT_KEY_GOTHIC_18_BOLD), GRect(4, y, cw, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
    return;
  }
  snprintf(buf, sizeof(buf), "base %s%d%%", pct > 0 ? "+" : "", pct);
  graphics_draw_text(ctx, buf, GFONT(FONT_KEY_GOTHIC_18), GRect(4, y, cw, 22),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  if (g.qty[s_tg]) {
    int pl = p - (int)g.avg[s_tg];
    y += 20;
    snprintf(buf, sizeof(buf), "paid $%d", g.avg[s_tg]);
    graphics_draw_text(ctx, buf, GFONT(FONT_KEY_GOTHIC_18), GRect(4, y, cw, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
    y += 20;
    graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(pl >= 0 ? GColorGreen : GColorRed, GColorWhite));
    snprintf(buf, sizeof(buf), "P/L %s$%d ea", pl >= 0 ? "+" : "-", abs(pl));
    graphics_draw_text(ctx, buf, GFONT(FONT_KEY_GOTHIC_18_BOLD), GRect(4, y, cw, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
    y += 22;
    graphics_context_set_text_color(ctx, GColorWhite);
    snprintf(buf, sizeof(buf), "have %d", g.qty[s_tg]);
    graphics_draw_text(ctx, buf, GFONT(FONT_KEY_GOTHIC_18), GRect(4, y, cw, 22),
                       GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, NULL);
  }
  // button hints on the right edge
  graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(GColorCyan, GColorWhite));
  GFont f = GFONT(FONT_KEY_GOTHIC_18_BOLD);
  graphics_draw_text(ctx, "BUY", f, GRect(w - 38, 24, 36, 22), GTextOverflowModeFill, GTextAlignmentRight, NULL);
  graphics_draw_text(ctx, STEP_LBL[s_step], f, GRect(w - 38, h / 2 - 11, 36, 22), GTextOverflowModeFill, GTextAlignmentRight, NULL);
  graphics_draw_text(ctx, "SELL", f, GRect(w - 38, h - 48, 36, 22), GTextOverflowModeFill, GTextAlignmentRight, NULL);
}

static void trade_buy(ClickRecognizerRef r, void *c) {
  if (banned(g.loc, s_tg) || do_buy(s_tg, STEPS[s_step]) <= 0) { vibes_short_pulse(); return; }
  layer_mark_dirty(s_trade_layer);
}
static void trade_sell(ClickRecognizerRef r, void *c) {
  if (banned(g.loc, s_tg) || do_sell(s_tg, STEPS[s_step]) <= 0) { vibes_short_pulse(); return; }
  layer_mark_dirty(s_trade_layer);
}
static void trade_step(ClickRecognizerRef r, void *c) {
  s_step = (s_step + 1) % 4;
  layer_mark_dirty(s_trade_layer);
}
static void trade_cc(void *ctx) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 150, trade_buy);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 150, trade_sell);
  window_single_click_subscribe(BUTTON_ID_SELECT, trade_step);
}
static void trade_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_trade_layer = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_trade_layer, trade_draw);
  layer_add_child(root, s_trade_layer);
  window_set_click_config_provider(w, trade_cc);
}
static void trade_unload(Window *w) {
  layer_destroy(s_trade_layer);
  save_game();
  app_timer_register(0, deferred_destroy, w);
}
static void push_trade(int good) {
  s_tg = good;
  Window *w = window_create();
  window_set_background_color(w, GColorBlack);
  window_set_window_handlers(w, (WindowHandlers){.load = trade_load, .unload = trade_unload});
  window_stack_push(w, true);
}

// ---------------------------------------------------------------- game over / trip end
static void game_over(const char *reason) {
  int32_t worth = g.hull > 0 ? net_worth() : g.cash + g.bank - g.debt;
  int32_t best = persist_exists(KEY_BEST) ? persist_read_int(KEY_BEST) : 0;
  char w[16];
  money(w, sizeof(w), worth);
  const char *rk = rank_for(worth);
  bool record = worth > best;
  if (record) persist_write_int(KEY_BEST, worth);
  snprintf(s_msg, sizeof(s_msg), "GAME OVER\n%s\nNet worth %s\nRank: %s\n%s\nA new game begins.", reason, w, rk,
           record ? "NEW BEST!" : "");
  new_game();
  save_game();
  show_msg();
}

// ---------------------------------------------------------------- refuelling and repairs
static int refuel_units(void) {   // how much can be bought here with the cash in hand
  int n = max_fuel() - g.fuel, afford = g.cash / fuel_price();
  return n < afford ? n : afford;
}
static bool refuel(void) {
  int n = refuel_units();
  if (n <= 0) return false;
  g.fuel += n;
  g.cash -= n * fuel_price();
  return true;
}
static int repair_units(void) {
  int n = max_hull() - g.hull, afford = g.cash / repair_price();
  return n < afford ? n : afford;
}
static bool repair(void) {
  int n = repair_units();
  if (n <= 0) return false;
  g.hull += n;
  g.cash -= n * repair_price();
  return true;
}
static void rep_header(char *b, size_t n) { snprintf(b, n, "Repair?  Hull %d/%d", g.hull, max_hull()); }
static int yesno_count(void) { return 2; }
static void rep_row(int i, char *t, char *s) {
  if (i == 0) {
    int n = repair_units();
    strcpy(t, "Yes, repair");
    snprintf(s, S_LEN, "+%d hull for $%d", n, n * repair_price());
  } else {
    strcpy(t, "No");
    snprintf(s, S_LEN, "Keep $%ld", (long)g.cash);
  }
}
static bool rep_select(int i) {
  if (i == 0) repair();
  window_stack_pop(true);
  return false;
}
static const Screen REP_SC = {rep_header, yesno_count, rep_row, rep_select};

static Window *s_rep_win;   // repair prompt waiting under the refuel prompt
static void fuel_header(char *b, size_t n) { snprintf(b, n, "Refuel?  Fuel %d/%d", g.fuel, max_fuel()); }
static void fuel_row(int i, char *t, char *s) {
  if (i == 0) {
    int n = refuel_units();
    strcpy(t, "Yes, refuel");
    snprintf(s, S_LEN, "+%d fuel for $%d", n, n * fuel_price());
  } else {
    strcpy(t, "No");
    snprintf(s, S_LEN, "Keep $%ld", (long)g.cash);
  }
}
static bool fuel_select(int i) {
  if (i == 0) refuel();
  if (s_rep_win && repair_units() <= 0) window_stack_remove(s_rep_win, false);   // fuel took the cash
  s_rep_win = NULL;
  window_stack_pop(true);
  return false;
}
static const Screen FUEL_SC = {fuel_header, yesno_count, fuel_row, fuel_select};

static void finish_trip(void) {
  if (g.hull <= 0) { game_over("Your ship was destroyed."); return; }
  if (g.day >= MAX_DAY) { game_over("Your trading licence has expired."); return; }
  static char news[100], e[80];   // static: the app stack is small and a screen is pushed below
  news[0] = 0;
  if (s_newev) {
    event_text(e, sizeof(e));
    snprintf(news, sizeof(news), "NEWS: %s\n", e);
  }
  snprintf(s_msg, sizeof(s_msg), "Docked at %s.\nDay %d of %d.\n%s%s", SYS[g.loc].name, g.day, MAX_DAY, news, s_log);
  // pushed bottom up: dismissing the docking report shows refuel, then repair
  s_rep_win = repair_units() > 0 ? push_screen(&REP_SC) : NULL;
  if (refuel_units() > 0) push_screen(&FUEL_SC);
  show_msg();
}

// ---------------------------------------------------------------- encounters
static int s_enc_power;
static int wealth_bonus(void) {   // richer captains attract tougher pirates
  int b = (cargo_value() + g.cash) / 1500;
  return b > 40 ? 40 : b;
}

static int win_pct(void) {
  int need = s_enc_power - (gun_power() + (g.hull + g.shield) / 6);
  if (need <= 0) return 100;
  if (need >= 35) return 0;
  return (35 - need) * 100 / 35;
}
static int flee_pct(void) { return SHIPS[g.ship].flee; }
static int bribe_fee(void) {
  int f = g.cash / 6;
  return f < 100 ? 100 : f;
}
static int lose_cargo(int num, int den) {
  int tot = 0;
  for (int i = 0; i < NG; i++) {
    int l = g.qty[i] * num / den;
    g.qty[i] -= l;
    tot += l;
    if (!g.qty[i]) g.avg[i] = 0;
  }
  return tot;
}

static void enc_header(char *b, size_t n) { snprintf(b, n, "PIRATES!%sHull %d  Shield %d", HDR_SEP, g.hull, g.shield); }
static int enc_count(void) { return 4; }
static void enc_row(int i, char *t, char *s) {
  switch (i) {
    case 0: strcpy(t, "Fight"); snprintf(s, S_LEN, "Win ~%d%%", win_pct()); break;
    case 1: strcpy(t, "Flee"); snprintf(s, S_LEN, "Escape ~%d%%", flee_pct()); break;
    case 2: strcpy(t, "Bribe"); snprintf(s, S_LEN, "Pay $%d", bribe_fee()); break;
    default: strcpy(t, "Surrender"); strcpy(s, "Lose half your cargo"); break;
  }
}
static bool enc_select(int i) {
  if (i == 2 && g.cash < bribe_fee()) { vibes_short_pulse(); return false; }
  window_stack_pop(false);
  switch (i) {
    case 0: {
      int roll = (int)rnd(35);
      if (gun_power() + (g.hull + g.shield) / 6 + roll >= s_enc_power) {
        int loot = 100 + (int)rnd(200), dmg = (int)rnd(20);
        g.cash += loot;
        damage(dmg);
        LOGF("You beat the pirates!\nSalvaged $%d. Damage %d.", loot, dmg);
      } else {
        int dmg = 20 + (int)rnd(31), lost = lose_cargo(1, 2), stolen = g.cash / 5;
        damage(dmg);
        g.cash -= stolen;
        LOGF("The pirates win.\nDamage %d, %d cargo and $%d stolen.", dmg, lost, stolen);
      }
      break;
    }
    case 1:
      if ((int)rnd(100) < flee_pct()) {
        LOGF("You outran the pirates!");
      } else {
        int dmg = 10 + (int)rnd(16), lost = lose_cargo(1, 3), stolen = g.cash / 10;
        damage(dmg);
        g.cash -= stolen;
        LOGF("They caught you.\nDamage %d, %d cargo and $%d stolen.", dmg, lost, stolen);
      }
      break;
    case 2: {
      int fee = bribe_fee();
      g.cash -= fee;
      LOGF("You paid the pirates $%d to leave you alone.", fee);
      break;
    }
    default: {
      int lost = lose_cargo(1, 2);
      LOGF("You surrendered. %d cargo taken, ship unharmed.", lost);
    }
  }
  finish_trip();
  return false;
}
static const Screen ENC_SC = {enc_header, enc_count, enc_row, enc_select};

// ---------------------------------------------------------------- travel
static int sys_of_row(int r) { return r + (r >= g.loc ? 1 : 0); }

static void makes(int sys, char *out) {   // goods that are cheapest at this system
  out[0] = 0;
  for (int i = 0; i < NG; i++)
    if (HOME[i] == sys) strcat(out, GOOD_ABBR[i]);
}

static void trv_header(char *b, size_t n) { snprintf(b, n, "Fuel %d/%d%s*=out of range", g.fuel, max_fuel(), HDR_SEP); }
static int trv_count(void) { return NS - 1; }
static void trv_row(int i, char *t, char *s) {
  int d = sys_of_row(i);
  char c[8];
  makes(d, c);
  snprintf(t, T_LEN, "%s %s", SYS[d].name, STARS[SYS[d].danger]);
  snprintf(s, S_LEN, "F%d%s %dd Makes %s%s", fuel_need(d), fuel_need(d) > max_fuel() ? "*" : "", travel_days(d), c,
           SYS[d].law ? " noAr" : "");
}
static bool trv_select(int i) {
  int d = sys_of_row(i), need = fuel_need(d), days = travel_days(d);
  if (need > max_fuel()) {
    SHOW_MSGF("Out of range.\nNeed %d fuel but the %s tank holds %d. Sell cargo (a heavy hold burns more) or hop via another system.",
              need, SHIPS[g.ship].name, max_fuel());
    return false;
  }
  if (g.fuel < need) {
    SHOW_MSGF("Not enough fuel.\nNeed %d, have %d.\nRefuel at the Shipyard.", need, g.fuel);
    return false;
  }
  window_stack_pop(false);
  remember();
  g.fuel -= need;
  g.shield = max_shield();
  s_log[0] = 0;
  s_newev = false;
  for (int k = 0; k < days; k++) new_day();
  g.loc = d;
  remember();
  int fee = dock_fee();
  charge(fee);
  LOGF("Dock fee $%d.\n", fee);
  if (g.qty[ARMS] && SYS[d].law && rnd(100) < 40) {
    int lost = g.qty[ARMS], fine = 200 + lost * 20;
    g.qty[ARMS] = 0;
    g.avg[ARMS] = 0;
    charge(fine);
    LOGF("Customs seized %d Arms! Fine $%d.\n", lost, fine);
  }
  int cv = cargo_value();
  int r = (int)rnd(100), pc = 6 + SYS[d].danger * 4 + (cv / 2500 > 10 ? 10 : cv / 2500);
  if (r < pc) {
    s_enc_power = 25 + g.day / 3 + SYS[d].danger * 5 + (int)rnd(30) + wealth_bonus();
    push_screen(&ENC_SC);
    return false;
  } else if (r < pc + 6) {
    int dmg = 5 + (int)rnd(15), lf = 1 + (int)rnd(3);
    damage(dmg);
    g.fuel = g.fuel > lf ? g.fuel - lf : 0;
    LOGF("Ion storm! Damage %d, fuel -%d.", dmg, lf);
  } else if (r < pc + 13) {
    if (rnd(2)) {
      int c = 100 + (int)rnd(400);
      g.cash += c;
      LOGF("You found a derelict and salvaged $%d.", c);
    } else {
      int gi = (int)rnd(NG), n = 1 + (int)rnd(8), space = hold_cap() - hold_used();
      if (n > space) n = space;
      if (n > 0) {
        g.avg[gi] = ((int32_t)g.avg[gi] * g.qty[gi]) / (g.qty[gi] + n);
        g.qty[gi] += n;
        LOGF("Derelict cargo pod: +%d %s (free!).", n, GOOD_NAME[gi]);
      } else {
        LOGF("A derelict drifts by, but your hold is full.");
      }
    }
  }
  finish_trip();
  return false;
}
static const Screen TRV_SC = {trv_header, trv_count, trv_row, trv_select};

// ---------------------------------------------------------------- market
static void mkt_header(char *b, size_t n) {
  char m[16];
  money(m, sizeof(m), g.cash);
  snprintf(b, n, "%s  Hold %d/%d", m, hold_used(), hold_cap());
}
static int mkt_count(void) { return NG; }
static void mkt_row(int i, char *t, char *s) {
  int pct = px(i) * 100 / GOOD_BASE[i] - 100;
  snprintf(t, T_LEN, "%s  $%d", GOOD_NAME[i], px(i));
  if (banned(g.loc, i)) strcpy(s, "BANNED here (customs)");
  else if (g.qty[i]) snprintf(s, S_LEN, "Have %d @%d  %s%d%%", g.qty[i], g.avg[i], pct > 0 ? "+" : "", pct);
  else snprintf(s, S_LEN, "%s%d%% vs base", pct > 0 ? "+" : "", pct);
}
static bool mkt_select(int i) {
  push_trade(i);
  return false;
}
static const Screen MKT_SC = {mkt_header, mkt_count, mkt_row, mkt_select};

// ---------------------------------------------------------------- ship yard
static void shp_header(char *b, size_t n) {
  char m[16];
  money(m, sizeof(m), g.cash);
  snprintf(b, n, "%s  Hull %d/%d Sh %d", m, g.hull, max_hull(), max_shield());
}
static int shp_count(void) { return NSHIP + 2; }
static int ship_net(int i) { return SHIPS[i].price - SHIPS[g.ship].price * TRADE_IN / 100; }
// rows: 0 refuel, 1 repair, then the ships
static void shp_row(int row, char *t, char *s) {
  int i = row - 2;
  if (i >= 0) {
    const Ship *sh = &SHIPS[i];
    snprintf(t, T_LEN, "%s%s", sh->name, i == g.ship ? " (yours)" : "");
    if (i == g.ship) snprintf(s, S_LEN, "C%d R%d G%d S%d H%d", sh->hold, sh->fuel, sh->gun, sh->shield, sh->hull);
    else snprintf(s, S_LEN, "$%d C%d R%d G%d S%d", ship_net(i), sh->hold, sh->fuel, sh->gun, sh->shield);
  } else if (row == 0) {
    strcpy(t, "Refuel");
    snprintf(s, S_LEN, "%d/%d  $%d/unit", g.fuel, max_fuel(), fuel_price());
  } else {
    strcpy(t, "Repair hull");
    snprintf(s, S_LEN, "%d/%d  $%d/pt", g.hull, max_hull(), repair_price());
  }
}
static bool shp_select(int row) {
  int i = row - 2;
  if (i >= 0) {
    if (i == g.ship) {
      SHOW_MSGF("%s\nC cargo, R tank range, G weapon power, S shield, H hull.\nTrade-in pays %d%% of the ship price.",
                SHIPS[i].name, TRADE_IN);
      return false;
    }
    int net = ship_net(i);
    if (hold_used() > SHIPS[i].hold) {
      SHOW_MSGF("Hold too small.\nSell cargo first: the %s carries %d.", SHIPS[i].name, SHIPS[i].hold);
      return false;
    }
    if (net > 0 && g.cash < net) { SHOW_MSGF("Not enough credits.\nNeed $%d.", net); return false; }
    g.cash -= net;
    g.hull = g.hull * SHIPS[i].hull / max_hull();
    g.ship = i;
    if (g.fuel > max_fuel()) g.fuel = max_fuel();
    g.shield = max_shield();
    vibes_short_pulse();
  } else if (row == 0) {
    if (!refuel()) { vibes_short_pulse(); return false; }
  } else {
    if (!repair()) { vibes_short_pulse(); return false; }
  }
  return true;
}
static const Screen SHP_SC = {shp_header, shp_count, shp_row, shp_select};

// ---------------------------------------------------------------- bank
static void bnk_header(char *b, size_t n) {
  char m[16], d[16];
  money(m, sizeof(m), g.cash);
  money(d, sizeof(d), g.debt);
  snprintf(b, n, "%s  Debt %s", m, d);
}
static int bnk_count(void) { return 6; }
static void bnk_row(int i, char *t, char *s) {
  switch (i) {
    case 0: strcpy(t, "Borrow $500"); snprintf(s, S_LEN, "Debt %ld/%d, 1%%/day", (long)g.debt, DEBT_MAX); break;
    case 1: strcpy(t, "Repay $500"); strcpy(s, "Owed: loan shark"); break;
    case 2: strcpy(t, "Repay all you can"); snprintf(s, S_LEN, "Owe $%ld", (long)g.debt); break;
    case 3: strcpy(t, "Deposit $500"); snprintf(s, S_LEN, "Savings $%ld, 0.3%%/day", (long)g.bank); break;
    case 4: strcpy(t, "Withdraw $500"); snprintf(s, S_LEN, "Savings $%ld", (long)g.bank); break;
    default: strcpy(t, "Withdraw all"); snprintf(s, S_LEN, "Savings $%ld", (long)g.bank); break;
  }
}
static int imin(int a, int b) { return a < b ? a : b; }
static bool bnk_select(int i) {
  int32_t amt = 0;
  switch (i) {
    case 0:
      amt = imin(500, DEBT_MAX - g.debt);
      if (amt > 0) { g.cash += amt; g.debt += amt; }
      break;
    case 1: case 2:
      amt = imin(i == 1 ? 500 : 1 << 30, imin(g.cash, g.debt));
      if (amt > 0) { g.cash -= amt; g.debt -= amt; }
      break;
    case 3:
      amt = imin(500, g.cash);
      if (amt > 0) { g.cash -= amt; g.bank += amt; }
      break;
    default:
      amt = imin(i == 4 ? 500 : 1 << 30, g.bank);
      if (amt > 0) { g.cash += amt; g.bank -= amt; }
  }
  if (amt <= 0) vibes_short_pulse();
  return true;
}
static const Screen BNK_SC = {bnk_header, bnk_count, bnk_row, bnk_select};

// ---------------------------------------------------------------- new game confirm
static void cfm_header(char *b, size_t n) { snprintf(b, n, "Abandon this run?"); }
static int cfm_count(void) { return 2; }
static void cfm_row(int i, char *t, char *s) {
  if (i == 0) { strcpy(t, "Yes, start over"); strcpy(s, "Current run is lost"); }
  else strcpy(t, "No, keep playing");
}
static bool cfm_select(int i) {
  if (i == 0) new_game();
  window_stack_pop(true);
  return false;
}
static const Screen CFM_SC = {cfm_header, cfm_count, cfm_row, cfm_select};

// ---------------------------------------------------------------- intel (last seen prices)
static void int_header(char *b, size_t n) { snprintf(b, n, "Last seen prices"); }
static int int_count(void) { return NS; }
static void int_row(int i, char *t, char *s) {
  snprintf(t, T_LEN, "%s", SYS[i].name);
  if (i == g.loc) strcpy(s, "here now");
  else snprintf(s, S_LEN, "seen %d days ago", g.day - g.seen_day[i]);
}
static bool int_select(int i) {
  int n = snprintf(s_msg, sizeof(s_msg), "%s\n", SYS[i].name);
  if (i == g.loc) n += snprintf(s_msg + n, sizeof(s_msg) - n, "(here, live)\n");
  else n += snprintf(s_msg + n, sizeof(s_msg) - n, "(seen %dd ago)\n", g.day - g.seen_day[i]);
  for (int k = 0; k < NG; k++) {
    int p = px_of(i, i == g.loc ? mkt[i][k] : seen[i][k]);
    int pct = p * 100 / GOOD_BASE[k] - 100;
    n += snprintf(s_msg + n, sizeof(s_msg) - n, "%s $%d %s%d%%%s\n", GOOD_NAME[k], p, pct > 0 ? "+" : "", pct,
                  banned(i, k) ? " BAN" : "");
  }
  show_msg();
  return false;
}
static const Screen INT_SC = {int_header, int_count, int_row, int_select};

// ---------------------------------------------------------------- star map
static const char *const SYS_SHORT[NS] = {"Sol", "Agri", "Iron", "Vega", "Kepler", "Hades", "Frost", "Oasis"};
static int s_map_sel;
static Layer *s_map_layer;

#define MAP_BAR(w) ((w) >= 200 ? 44 : 34)   // height of the info bar under the map
static GPoint map_point(int sys, GSize area) {   // same scale on both axes, so screen distance matches fuel use
  int sx = (area.w - 44) * 16 / 17, sy = (area.h - 24) * 16 / 16;   // systems span x 2..19, y 3..19
  int k = sx < sy ? sx : sy;                                          // pixels per map unit, x16
  return GPoint((area.w - 17 * k / 16) / 2 + ((int)SYS[sys].x - 2) * k / 16,
                6 + (area.h - 24 - k) / 2 + ((int)SYS[sys].y - 3) * k / 16);
}
static void map_draw(Layer *l, GContext *ctx) {
  GRect b = layer_get_bounds(l);
  bool wide = b.size.w >= 200;
  int bar = MAP_BAR(b.size.w), line = bar / 2;
  GSize area = GSize(b.size.w, b.size.h - bar);
  GFont small = GFONT(wide ? FONT_KEY_GOTHIC_18 : FONT_KEY_GOTHIC_14);
  GFont bold = GFONT(wide ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14_BOLD);
  if (s_map_sel != g.loc) {
    graphics_context_set_stroke_color(ctx, PBL_IF_COLOR_ELSE(GColorLightGray, GColorWhite));
    graphics_draw_line(ctx, map_point(g.loc, area), map_point(s_map_sel, area));
  }
  for (int i = 0; i < NS; i++) {
    GPoint p = map_point(i, area);
    bool here = i == g.loc, reach = here || fuel_need(i) <= g.fuel;
    graphics_context_set_fill_color(ctx, PBL_IF_COLOR_ELSE(here ? GColorYellow : reach ? GColorGreen : GColorRed, GColorWhite));
    graphics_fill_circle(ctx, p, here ? 5 : 3);
    if (i == s_map_sel) {
      graphics_context_set_stroke_color(ctx, GColorWhite);
      graphics_draw_circle(ctx, p, 8);
    }
    graphics_context_set_text_color(ctx, PBL_IF_COLOR_ELSE(here ? GColorYellow : GColorWhite, GColorWhite));
    graphics_draw_text(ctx, SYS_SHORT[i], i == s_map_sel || here ? bold : small,
                       GRect(p.x - 28, p.y + 3, 56, 20), GTextOverflowModeFill, GTextAlignmentCenter, NULL);
  }
  graphics_context_set_fill_color(ctx, COL_HDR);
  graphics_fill_rect(ctx, GRect(0, area.h, b.size.w, bar), 0, GCornerNone);
  graphics_context_set_text_color(ctx, GColorWhite);
  static char t[48];   // static: the app stack is small
  snprintf(t, sizeof(t), "%s %s", SYS[s_map_sel].name, STARS[SYS[s_map_sel].danger]);
  graphics_draw_text(ctx, t, bold, GRect(4, area.h - 2, b.size.w - 8, line + 2),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
  if (s_map_sel == g.loc) snprintf(t, sizeof(t), "You are here");
  else {
    int need = fuel_need(s_map_sel);
    if (need > max_fuel()) snprintf(t, sizeof(t), "Fuel %d: out of range", need);
    else snprintf(t, sizeof(t), "Fuel %d of %d, %d days", need, g.fuel, travel_days(s_map_sel));
  }
  graphics_draw_text(ctx, t, small, GRect(4, area.h + line - 3, b.size.w - 8, line + 3),
                     GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, NULL);
}
static void map_move(int step) {
  s_map_sel = (s_map_sel + step + NS) % NS;
  layer_mark_dirty(s_map_layer);
}
#ifdef PBL_TOUCH
static void map_touch(const TouchEvent *e, void *ctx) {   // touching or dragging picks the nearest system
  if (e->type == TouchEvent_Liftoff) return;
  GRect b = layer_get_bounds(s_map_layer);   // full screen, so touch and layer coordinates match
  GSize area = GSize(b.size.w, b.size.h - MAP_BAR(b.size.w));
  if (e->y >= area.h) return;
  int best = -1, best_d = 32 * 32;           // ignore touches in empty space
  for (int i = 0; i < NS; i++) {
    GPoint p = map_point(i, area);
    int dx = e->x - p.x, dy = e->y - (p.y + 6), d = dx * dx + dy * dy;   // centre of dot and label
    if (d < best_d) { best = i; best_d = d; }
  }
  if (best >= 0 && best != s_map_sel) {
    s_map_sel = best;
    layer_mark_dirty(s_map_layer);
  }
}
static void map_appear(Window *w) { touch_service_subscribe(map_touch, NULL); }
static void map_disappear(Window *w) { touch_service_unsubscribe(); }
#endif
static void map_up(ClickRecognizerRef r, void *c) { map_move(-1); }
static void map_down(ClickRecognizerRef r, void *c) { map_move(1); }
static void map_cc(void *ctx) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, 200, map_up);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, 200, map_down);
}
static void map_load(Window *w) {
  Layer *root = window_get_root_layer(w);
  s_map_layer = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_map_layer, map_draw);
  layer_add_child(root, s_map_layer);
  window_set_click_config_provider(w, map_cc);
}
static void map_unload(Window *w) {
  layer_destroy(s_map_layer);
  app_timer_register(0, deferred_destroy, w);
}
static void push_map(void) {
  s_map_sel = g.loc;
  Window *w = window_create();
  window_set_background_color(w, GColorBlack);
  window_set_window_handlers(w, (WindowHandlers){.load = map_load, .unload = map_unload,
#ifdef PBL_TOUCH
    .appear = map_appear, .disappear = map_disappear,
#endif
  });
  window_stack_push(w, true);
}

// ---------------------------------------------------------------- hub
static void hub_header(char *b, size_t n) {
  char m[16];
  money(m, sizeof(m), g.cash);
  snprintf(b, n, "Day %d/%d  %s", g.day, MAX_DAY, m);
}
static int hub_count(void) { return 9; }
static void hub_row(int i, char *t, char *s) {
  char m[16];
  switch (i) {
    case 0: strcpy(t, "Market"); snprintf(s, S_LEN, "%s  Hold %d/%d", SYS[g.loc].name, hold_used(), hold_cap()); break;
    case 1: strcpy(t, "Travel"); snprintf(s, S_LEN, "Fuel %d/%d", g.fuel, max_fuel()); break;
    case 2: strcpy(t, "Map"); strcpy(s, "Where the systems are"); break;
    case 3: strcpy(t, "Shipyard"); snprintf(s, S_LEN, "%s  Hull %d/%d", SHIPS[g.ship].name, g.hull, max_hull()); break;
    case 4: strcpy(t, "Bank"); snprintf(s, S_LEN, "Debt $%ld", (long)g.debt); break;
    case 5: strcpy(t, "Intel"); strcpy(s, "Prices you last saw"); break;
    case 6:
      strcpy(t, "News");
      if (g.ev_pct) snprintf(s, S_LEN, "%s%s @ %s", g.ev_pct > 100 ? "+" : "-", GOOD_NAME[g.ev_good], SYS[g.ev_sys].name);
      else strcpy(s, "Markets calm");
      break;
    case 7:
      strcpy(t, "Captain's Log");
      money(m, sizeof(m), net_worth());
      snprintf(s, S_LEN, "Worth %s", m);
      break;
    default: {
      strcpy(t, "New Game");
      int32_t best = persist_exists(KEY_BEST) ? persist_read_int(KEY_BEST) : 0;
      money(m, sizeof(m), best);
      snprintf(s, S_LEN, "Best %s", m);
    }
  }
}
static bool hub_select(int i) {
  switch (i) {
    case 0: push_screen(&MKT_SC); break;
    case 1: push_screen(&TRV_SC); break;
    case 2: push_map(); break;
    case 3: push_screen(&SHP_SC); break;
    case 4: push_screen(&BNK_SC); break;
    case 5: push_screen(&INT_SC); break;
    case 6: {
      char e[100];
      event_text(e, sizeof(e));
      SHOW_MSGF("GALACTIC NEWS\n\n%s\n\nEvery good is cheapest at its home system and dearer the farther you carry it. "
                "Buying raises a price and selling lowers it, so spread your cargo; prices drift back over a few days. "
                "Arms are contraband in law-abiding systems. Pirates steal cash (20%% if you lose a fight) and scale with your wealth: keep spare money in the Bank.", e);
      break;
    }
    case 7: {
      char w[16], c[16], b[16], d[16];
      int32_t worth = net_worth();
      money(w, sizeof(w), worth);
      money(c, sizeof(c), g.cash);
      money(b, sizeof(b), g.bank);
      money(d, sizeof(d), g.debt);
      SHOW_MSGF("CAPTAIN'S LOG\nDay %d of %d at %s\nWorth %s (%s)\nCash %s  Bank %s\nDebt %s\nHold %d/%d  Fuel %d/%d\n"
                "Hull %d/%d  Shield %d\nShip: %s\nGuns %d  Range %d\nCrew $%d/day, dock fee $%d",
                g.day, MAX_DAY, SYS[g.loc].name, w, rank_for(worth), c, b, d, hold_used(), hold_cap(), g.fuel,
                max_fuel(), g.hull, max_hull(), max_shield(), SHIPS[g.ship].name, gun_power(), max_fuel(), wage(),
                dock_fee());
      break;
    }
    default: push_screen(&CFM_SC);
  }
  return false;
}
static const Screen HUB_SC = {hub_header, hub_count, hub_row, hub_select};

// ---------------------------------------------------------------- app
static void init(void) {
  load_game();
  push_screen(&HUB_SC);
}
static void deinit(void) { save_game(); }

int main(void) {
  init();
  app_event_loop();
  deinit();
}
