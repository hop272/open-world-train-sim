extends CanvasLayer
## OpenRails-style pause window, Key Commands page and Content Report page.
## Match of the Rust Open World src/menu_pause.rs look and wording.
## Black panel, thin white border, white text rows, thin white lines.
## API: setup(host), open(notice), close(), is_menu_open(), set_notice(s),
##      handle_key(event_key) -> bool, refresh_report().

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

const BG := Color(0.0, 0.0, 0.0, 0.97)
const WHITE := Color(1.0, 1.0, 1.0, 1.0)
const DIM := Color(0.72, 0.72, 0.72, 1.0)
const LINE := Color(0.92, 0.92, 0.92, 1.0)
const HOVER := Color(0.16, 0.16, 0.16, 1.0)
const PRESSED := Color(0.27, 0.27, 0.27, 1.0)
const OVERLAY := Color(0.0, 0.0, 0.0, 0.12)

const ROW_LABELS := [
	["resume", "Continue playing (Esc)"],
	["save", "Save your game (F6)"],
	["load", "Load saved session (F9)"],
	["help", "Key Commands (F1)"],
	["report", "Content report (F10)"],
	["restart", "Restart (Backspace)"],
	["menu", "Main menu"],
	["quit", "Quit Open World Train Sim (Alt + F4)"],
]

# Godot Open World key list, matching the real bindings in train_session.gd,
# main.gd and the pause menu. Split at PAUSE MENU for two columns. Actions
# that cannot work yet (G, X, Z) are marked with * and explained in NOTES.
const CONTROLS_TEXT := """DRIVING
  W / S, Up / Down ...... Throttle up / down
  D / A, Right / Left ... Brake apply / release
  R ..................... Reverser
  Space ................. Horn
  H (hold) / O .......... Bell / mute sound
  - / = ................. Volume down / up
  F4 .................... Sound list panel (F4 closes)
  X * ................... Cancel AWS warning
  G * ................... Switch points: normal / branch
  Z * ................... Electric supply override
  F6 / F9 ............... Save session / load saved session
  F3 .................... FPS counter on / off
  F11 ................... Minimap off / small / large
  F12 ................... Hide / show HUD and minimap
  F7 / F8 / Y ........... Time -/+ 30 min / next weather
  E / U ................. Emergency brake / headlights (Godot extras)
  V ..................... Cab look straight ahead

VIEWS
  1 Cab  2 Chase  3 Side  4 Overhead  5 Trackside  6 Free
  C / B ................. Cab / chase toggle / snap chase behind train
  T ..................... Next trackside spot (Trackside view)
  Right mouse ........... Look / orbit (hold); V resets cab look
  Mouse wheel ........... Chase zoom / move free camera
  Free camera:
    I / K ............... Move along the line
    J / L ............... Strafe left / right
    Q / E ............... Lower / raise (E raises here, not brake)
    Shift ............... Move faster
    N / M ............... Next station / next speed limit sign

PAUSE MENU
  Esc / Enter ........... Pause / continue playing
  F6 / F9 ............... Save your game / load saved session
  F1 / F10 / Backspace .. Key Commands / report / restart
  F11 / F12 ............. Minimap off / small / large; hide / show HUD

MAIN MENU
  Left / Right .......... Route
  Up / Down ............. Locomotive / consist
  M / V ................. Activity / direction
  [ / ] ................. Start point
  Enter ................. Start
  F9 .................... Resume / Replay...
  F2 or Tab ............. Options (B: browse content folder)
  F1 .................... Key Commands
  Esc ................... Quit

NOTES (this build; * = harmless hook)
  G: no switch branch data on Open World routes;
     logs the reason, changes nothing.
  X: no signal aspect model; no AWS warning can
     be active; logs only.
  Z: no electric supply warning source; toggles a
     flag and logs only.
  Free view: E raises, L strafes. Elsewhere E is
  emergency brake, U headlights. F4 sound panel;
  H bell hold; O mute; -/= volume.
"""

const REPORT_ROWS := 30

var _host = null
var _root: Control
var _regular: Font = null
var _bold: Font = null
var _mode := "menu"  # "menu", "help", "report"
var _help_overlay := false
var _notice := ""
var _hover := ""
var _report_scroll := 0
var _report_lines: Array = []
var _w := 1280.0
var _h := 720.0
var _panel := Rect2()
var _row_rects: Array = []
var _button_rects: Array = []
var _cond_rects: Array = []
var _live_rects: Dictionary = {}
const PAUSE_COND_ROWS := ["ow_time_mode", "ow_fixed_hour", "ow_start_hour", "ow_time_speed", "ow_weather_pick", "ow_wind_ms", "ow_visibility_m"]
const PAUSE_COND_CAPTIONS := {
	"ow_time_mode": "Mode", "ow_fixed_hour": "Fixed hour", "ow_start_hour": "Start hour",
	"ow_time_speed": "Speed", "ow_weather_pick": "Weather", "ow_wind_ms": "Wind", "ow_visibility_m": "Visibility",
}


func _ready() -> void:
	layer = 35
	_regular = _load_font(FONT_REGULAR)
	_bold = _load_font(FONT_BOLD)
	_root = Control.new()
	_root.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_root.mouse_filter = Control.MOUSE_FILTER_STOP
	add_child(_root)
	_root.draw.connect(_on_draw)
	_root.gui_input.connect(_on_gui_input)
	visible = false
	_root.visible = false
	set_process(false)


func _load_font(path: String) -> Font:
	if FileAccess.file_exists(path):
		var f := FontFile.new()
		if f.load_dynamic_font(path) == OK:
			return f
	return null


func _f(bold: bool) -> Font:
	if bold and _bold != null:
		return _bold
	if _regular != null:
		return _regular
	return ThemeDB.fallback_font


func setup(host_node) -> void:
	_host = host_node


func open(notice: String = "") -> void:
	_notice = notice
	_mode = "menu"
	_hover = ""
	_report_scroll = 0
	visible = true
	_root.visible = true
	set_process(true)
	_queue()


func close() -> void:
	visible = false
	_root.visible = false
	_mode = "menu"
	_help_overlay = false
	_hover = ""
	set_process(false)


func is_menu_open() -> bool:
	return visible and _mode == "menu"


func set_notice(s: String) -> void:
	_notice = s
	_queue()


func refresh_report() -> void:
	if _host != null and _host.has_method("_content_report_lines"):
		_report_lines = _host._content_report_lines()
	_queue()


func _process(_delta: float) -> void:
	if visible:
		_queue()


func _queue() -> void:
	if _root != null:
		_root.queue_redraw()


func open_help() -> void:
	_mode = "help"
	_hover = ""
	_queue()


func open_help_overlay() -> void:
	_help_overlay = true
	_mode = "help"
	_hover = ""
	_notice = ""
	visible = true
	_root.visible = true
	set_process(true)
	_queue()


func close_help_overlay() -> void:
	if _help_overlay:
		_help_overlay = false
		close()


func open_report() -> void:
	_mode = "report"
	_report_scroll = 0
	_hover = ""
	refresh_report()


func back_to_menu() -> void:
	_mode = "menu"
	_hover = ""
	_queue()


func handle_key(k: InputEventKey) -> bool:
	if not visible:
		return false
	var key: int = k.keycode
	if _mode == "help":
		if key == KEY_ESCAPE or key == KEY_F1 or key == KEY_ENTER or key == KEY_KP_ENTER or key == KEY_BACKSPACE:
			if _help_overlay:
				close_help_overlay()
			else:
				back_to_menu()
			return true
		return false
	if _mode == "report":
		var n: int = maxi(1, _report_lines.size())
		var max_start: int = maxi(0, n - REPORT_ROWS)
		if key == KEY_DOWN:
			_report_scroll = clampi(_report_scroll + 1, 0, max_start)
			_queue()
			return true
		if key == KEY_UP:
			_report_scroll = clampi(_report_scroll - 1, 0, max_start)
			_queue()
			return true
		if key == KEY_PAGEDOWN:
			_report_scroll = clampi(_report_scroll + 18, 0, max_start)
			_queue()
			return true
		if key == KEY_PAGEUP:
			_report_scroll = clampi(_report_scroll - 18, 0, max_start)
			_queue()
			return true
		if key == KEY_ESCAPE or key == KEY_F10 or key == KEY_ENTER or key == KEY_KP_ENTER or key == KEY_BACKSPACE:
			back_to_menu()
			return true
		return false
	# Pause menu rows.
	match key:
		KEY_ESCAPE, KEY_ENTER, KEY_KP_ENTER:
			_trigger("resume")
			return true
		KEY_F6:
			_trigger("save")
			return true
		KEY_F9:
			_trigger("load")
			return true
		KEY_F1:
			open_help()
			return true
		KEY_F10:
			open_report()
			return true
		KEY_BACKSPACE:
			_trigger("restart")
			return true
		KEY_F7:
			if _host != null and _host.has_method("_condition_key"):
				_host._condition_key("F7")
				_queue()
			return true
		KEY_F8:
			if _host != null and _host.has_method("_condition_key"):
				_host._condition_key("F8")
				_queue()
			return true
		KEY_Y:
			if _host != null and _host.has_method("_condition_key"):
				_host._condition_key("Y")
				_queue()
			return true
	return false


func _trigger(id: String) -> void:
	if _host == null:
		return
	match id:
		"resume":
			_host._pause_continue()
		"save":
			_host._pause_save()
		"load":
			_host._pause_load()
		"help":
			open_help()
		"report":
			open_report()
		"restart":
			_host._pause_restart()
		"menu":
			_host._pause_main_menu()
		"quit":
			_host._pause_quit()


func _layout() -> void:
	_w = _root.size.x
	_h = _root.size.y
	if _w < 100.0 or _h < 100.0:
		_w = 1280.0
		_h = 720.0
	_row_rects.clear()
	_button_rects.clear()
	_cond_rects.clear()
	_live_rects.clear()
	if _mode == "menu":
		var pw: float = minf(720.0, _w * 0.96)
		var ph: float = minf(452.0, _h * 0.94)
		_panel = Rect2((_w - pw) * 0.5, (_h - ph) * 0.5, pw, ph)
		var x: float = _panel.position.x + 8.0
		var y: float = _panel.position.y + 34.0
		for i in range(ROW_LABELS.size()):
			_row_rects.append(Rect2(x, y + float(i) * 33.0, 300.0 - 16.0, 33.0))
		var col_x: float = _panel.position.x + 300.0
		var rx: float = col_x + 8.0
		var rw: float = _panel.end.x - rx - 8.0
		var cy: float = _panel.position.y + 34.0
		var row_i := 0
		for key in PAUSE_COND_ROWS:
			if row_i == 0:
				cy += 28.0
			elif row_i == 4:
				cy += 88.0
			else:
				cy += 24.0
			var plus := Rect2(rx + rw - 20.0, cy + 2.0, 20.0, 20.0)
			var val := Rect2(plus.position.x - 3.0 - 92.0, cy + 2.0, 92.0, 20.0)
			var minus := Rect2(val.position.x - 3.0 - 20.0, cy + 2.0, 20.0, 20.0)
			_cond_rects.append({"key": key, "minus": minus, "value": val, "plus": plus, "y": cy})
			row_i += 1
		_live_rects["time"] = Rect2(rx + rw - 92.0, cy + 0.0, 0.0, 0.0)
		# Time live button sits under the 4 time rows (after 4th row at cy).
		var time_btn := Rect2(rx + rw - 92.0, _cond_rects[3]["y"] + 25.0, 92.0, 20.0)
		_live_rects["time"] = time_btn
		_live_rects["weather"] = Rect2(rx + rw - 108.0, _cond_rects[6]["y"] + 25.0, 108.0, 20.0)
	elif _mode == "help":
		var pw2: float = minf(920.0, _w * 0.96)
		var ph2: float = minf(664.0, _h * 0.94)
		_panel = Rect2((_w - pw2) * 0.5, (_h - ph2) * 0.5, pw2, ph2)
		_button_rects.append({"id": "close", "rect": Rect2(_panel.end.x - 16.0 - 88.0, _panel.end.y - 14.0 - 26.0, 88.0, 26.0)})
	else:
		var pw3: float = minf(1040.0, _w * 0.96)
		var ph3: float = minf(640.0, _h * 0.94)
		_panel = Rect2((_w - pw3) * 0.5, (_h - ph3) * 0.5, pw3, ph3)
		var by: float = _panel.end.y - 14.0 - 26.0
		var bw: float = (_panel.size.x - 20.0) / 3.0
		_button_rects.append({"id": "up", "rect": Rect2(_panel.position.x + 10.0, by, bw - 4.0, 26.0)})
		_button_rects.append({"id": "down", "rect": Rect2(_panel.position.x + 10.0 + bw, by, bw - 4.0, 26.0)})
		_button_rects.append({"id": "close", "rect": Rect2(_panel.position.x + 10.0 + 2.0 * bw, by, bw - 4.0, 26.0)})


func _hit(pos: Vector2) -> String:
	if _mode == "menu":
		for i in range(_row_rects.size()):
			if (_row_rects[i] as Rect2).has_point(pos):
				return "row:%s" % str(ROW_LABELS[i][0])
		for cr in _cond_rects:
			if (cr["minus"] as Rect2).has_point(pos):
				return "cond:%s:-1" % str(cr["key"])
			if (cr["plus"] as Rect2).has_point(pos) or (cr["value"] as Rect2).has_point(pos):
				return "cond:%s:1" % str(cr["key"])
		for lk in _live_rects.keys():
			if (_live_rects[lk] as Rect2).has_point(pos):
				return "live:" + str(lk)
	elif _mode == "help":
		for b in _button_rects:
			if (b["rect"] as Rect2).has_point(pos):
				return "btn:" + str(b["id"])
	else:
		for b in _button_rects:
			if (b["rect"] as Rect2).has_point(pos):
				return "btn:" + str(b["id"])
	return ""


func _on_gui_input(event: InputEvent) -> void:
	if not visible:
		return
	if event is InputEventMouseMotion:
		var id := _hit((event as InputEventMouseMotion).position)
		if id != _hover:
			_hover = id
			_queue()
		return
	if event is InputEventMouseButton:
		var mb: InputEventMouseButton = event
		if mb.button_index == MOUSE_BUTTON_WHEEL_DOWN and _mode == "report" and mb.pressed:
			var max_start: int = maxi(0, _report_lines.size() - REPORT_ROWS)
			_report_scroll = clampi(_report_scroll + 2, 0, max_start)
			_queue()
			return
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP and _mode == "report" and mb.pressed:
			_report_scroll = clampi(_report_scroll - 2, 0, maxi(0, _report_lines.size() - REPORT_ROWS))
			_queue()
			return
		if mb.button_index != MOUSE_BUTTON_LEFT or not mb.pressed:
			return
		var id2 := _hit(mb.position)
		if id2.begins_with("row:"):
			_trigger(id2.substr(4))
		elif id2.begins_with("cond:"):
			var parts := id2.substr(5).split(":")
			if parts.size() == 2 and _host != null and _host.has_method("_condition_step"):
				_host._condition_step(str(parts[0]), int(parts[1]))
				_queue()
		elif id2.begins_with("live:"):
			if _host != null and _host.has_method("_condition_step"):
				_host._condition_step("live", 0 if id2.substr(5) == "time" else 1)
				_queue()
		elif id2.begins_with("btn:"):
			var bid := id2.substr(4)
			if bid == "close":
				if _mode == "help" or _mode == "report":
					if _help_overlay:
						close_help_overlay()
					else:
						back_to_menu()
			elif bid == "up":
				_report_scroll = maxi(0, _report_scroll - 1)
				_queue()
			elif bid == "down":
				_report_scroll = clampi(_report_scroll + 1, 0, maxi(0, _report_lines.size() - REPORT_ROWS))
				_queue()


func _text(font: Font, x: float, y_top: float, s: String, fsize: float, col: Color, width: float = -1.0, align: int = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	_root.draw_string(font, Vector2(x, y_top + font.get_ascent(fsize)), s, align, width, int(round(fsize)), col)


func _frame(r: Rect2) -> void:
	_root.draw_rect(r, BG, true)
	_root.draw_rect(Rect2(r.position.x + 0.5, r.position.y + 0.5, r.size.x - 1.0, r.size.y - 1.0), WHITE, false, 1.0)


func _title(r: Rect2, title: String) -> void:
	var fb := _f(true)
	_text(fb, r.position.x, r.position.y + 7.0, title, 13.5, WHITE, r.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	_root.draw_line(Vector2(r.position.x, r.position.y + 33.0), Vector2(r.end.x, r.position.y + 33.0), LINE, 1.0)


func _on_draw() -> void:
	_layout()
	var fr := _f(false)
	var fb := _f(true)
	_root.draw_rect(Rect2(0.0, 0.0, _w, _h), OVERLAY, true)
	_frame(_panel)
	if _mode == "menu":
		_draw_pause(fr, fb)
	elif _mode == "help":
		_draw_help(fr, fb)
	else:
		_draw_report(fr, fb)


func _draw_pause(fr: Font, fb: Font) -> void:
	_title(_panel, "Pause Menu")
	# Left column rows: 300 px wide, thin white line below each row.
	for i in range(ROW_LABELS.size()):
		var r: Rect2 = _row_rects[i]
		var id := "row:" + str(ROW_LABELS[i][0])
		if _hover == id:
			_root.draw_rect(Rect2(_panel.position.x, r.position.y, 300.0, 33.0), HOVER, true)
		_text(fr, r.position.x, r.position.y + (33.0 - fr.get_height(13.5)) * 0.5, str(ROW_LABELS[i][1]), 13.5, WHITE, r.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		_root.draw_line(Vector2(_panel.position.x, r.position.y + 32.5), Vector2(_panel.position.x + 300.0, r.position.y + 32.5), LINE, 1.0)
	# Notice line under the rows (Rust SaveNoticeLabel: dim, centred).
	var ny: float = _panel.position.y + 34.0 + float(ROW_LABELS.size()) * 33.0 + 6.0
	if _notice != "":
		_root.draw_multiline_string(fr, Vector2(_panel.position.x + 8.0, ny + fr.get_ascent(11.0)), _notice, HORIZONTAL_ALIGNMENT_CENTER, 284.0, 11, -1, DIM)
	# Right column: working Open World Time and Weather controls.
	var col_x: float = _panel.position.x + 300.0
	_root.draw_line(Vector2(col_x, _panel.position.y + 34.0), Vector2(col_x, _panel.end.y), LINE, 1.0)
	var rx: float = col_x + 8.0
	var rw: float = _panel.end.x - rx - 8.0
	var ty: float = _panel.position.y + 34.0
	_text(fb, rx, ty + 5.0, "Open World time", 12.0, WHITE)
	_root.draw_line(Vector2(rx, ty + 23.0), Vector2(rx + rw, ty + 23.0), LINE, 1.0)
	var wy: float = _panel.position.y + 198.0
	_text(fb, rx, wy, "Open World weather", 12.0, WHITE)
	_root.draw_line(Vector2(rx, wy + 18.0), Vector2(rx + rw, wy + 18.0), LINE, 1.0)
	for cr in _cond_rects:
		var key := str(cr["key"])
		var cy := float(cr["y"])
		_text(fr, rx, cy + (20.0 - fr.get_height(10.5)) * 0.5, str(PAUSE_COND_CAPTIONS.get(key, key)), 10.5, WHITE, 140.0)
		for which in ["minus", "plus"]:
			var br: Rect2 = cr[which]
			var hid := "cond:%s:%s" % [key, "-1" if which == "minus" else "1"]
			_draw_button(fr, br, "-" if which == "minus" else "+", _hover == hid)
		var vr: Rect2 = cr["value"]
		var vt := ""
		if _host != null and _host.has_method("_option_value"):
			vt = str(_host._option_value(key))
		_text(fr, vr.position.x, vr.position.y + (vr.size.y - fr.get_height(10.5)) * 0.5, vt, 10.5, WHITE, vr.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	var tbtn: Rect2 = _live_rects["time"]
	_draw_button(fr, tbtn, "Use live time", _hover == "live:time")
	_text(fr, rx, tbtn.end.y + 3.0, str(_host._option_time_now_text()) if _host != null and _host.has_method("_option_time_now_text") else "", 9.5, DIM, rw)
	var wbtn: Rect2 = _live_rects["weather"]
	_draw_button(fr, wbtn, "Use live weather", _hover == "live:weather")
	_text(fr, rx, wbtn.end.y + 3.0, str(_host._option_weather_now_text()) if _host != null and _host.has_method("_option_weather_now_text") else "", 9.5, DIM, rw)
	_text(fr, rx, _panel.end.y - 24.0, "F7/F8: time -/+ 30 min.  Y: next weather.  Changes save at once.", 9.5, DIM, rw)


func _draw_help(fr: Font, fb: Font) -> void:
	_title(_panel, "Help - Key Commands")
	var left := ""
	var right := ""
	var in_right := false
	for line in CONTROLS_TEXT.split("\n"):
		if line.begins_with("PAUSE MENU"):
			in_right = true
		if in_right:
			right += line + "\n"
		else:
			left += line + "\n"
	var pad: float = 14.0
	var col_w: float = (_panel.size.x - pad * 3.0) * 0.5
	var top: float = _panel.position.y + 44.0
	_root.draw_multiline_string(fr, Vector2(_panel.position.x + pad, top + fr.get_ascent(11.0)), left.strip_edges(false, true), HORIZONTAL_ALIGNMENT_LEFT, col_w, 11, -1, WHITE)
	_root.draw_multiline_string(fr, Vector2(_panel.position.x + pad * 2.0 + col_w, top + fr.get_ascent(11.0)), right.strip_edges(false, true), HORIZONTAL_ALIGNMENT_LEFT, col_w, 11, -1, WHITE)
	_root.draw_line(Vector2(_panel.position.x, _panel.end.y - 46.0), Vector2(_panel.end.x, _panel.end.y - 46.0), LINE, 1.0)
	_text(fr, _panel.position.x + 8.0, _panel.end.y - 40.0, ("Esc or F1: close" if _help_overlay else "Esc or F1: back to the Pause Menu"), 11.0, DIM, _panel.size.x - 16.0, HORIZONTAL_ALIGNMENT_CENTER)
	for b in _button_rects:
		var r: Rect2 = b["rect"]
		_draw_button(fr, r, "Close", _hover == "btn:" + str(b["id"]))


func _draw_report(fr: Font, fb: Font) -> void:
	_title(_panel, "Content Report")
	refresh_report_silent()
	var n: int = _report_lines.size()
	var max_start: int = maxi(0, n - REPORT_ROWS)
	_report_scroll = clampi(_report_scroll, 0, max_start)
	var start: int = _report_scroll
	var end: int = mini(start + REPORT_ROWS, n)
	_text(fr, _panel.position.x + 10.0, _panel.position.y + 38.0, "Lines %d..%d of %d" % [start + 1 if n > 0 else 0, end, n], 11.0, DIM, _panel.size.x - 20.0, HORIZONTAL_ALIGNMENT_RIGHT)
	_root.draw_line(Vector2(_panel.position.x, _panel.position.y + 58.0), Vector2(_panel.end.x, _panel.position.y + 58.0), LINE, 1.0)
	var body_y: float = _panel.position.y + 66.0
	var line_h: float = 14.0
	for i in range(start, end):
		var ln: String = str(_report_lines[i])
		if ln.length() > 170:
			ln = ln.substr(0, 169) + "..."
		_text(fr, _panel.position.x + 10.0, body_y + float(i - start) * line_h, ln, 11.0, WHITE, _panel.size.x - 20.0)
	_root.draw_line(Vector2(_panel.position.x, _panel.end.y - 68.0), Vector2(_panel.end.x, _panel.end.y - 68.0), LINE, 1.0)
	var labels := {"up": "Scroll up", "down": "Scroll down", "close": "Close"}
	for b in _button_rects:
		var r2: Rect2 = b["rect"]
		var bid := str(b["id"])
		_draw_button(fr, r2, str(labels.get(bid, bid)), _hover == "btn:" + bid)
	_text(fr, _panel.position.x + 8.0, _panel.end.y - 62.0, "Up/Down: 1 line.  PageUp/PageDown: 18 lines.  Mouse wheel: scroll.  Esc, Enter or F10: back.", 10.5, DIM, _panel.size.x - 16.0, HORIZONTAL_ALIGNMENT_CENTER)


func refresh_report_silent() -> void:
	# Refresh the report text in place while paused (counts can change as tiles load).
	if _host != null and _host.has_method("_content_report_lines"):
		_report_lines = _host._content_report_lines()


func _draw_button(fr: Font, r: Rect2, label: String, hovered: bool) -> void:
	_root.draw_rect(r, HOVER if hovered else Color(0.0, 0.0, 0.0, 1.0), true)
	_root.draw_rect(Rect2(r.position.x + 0.5, r.position.y + 0.5, r.size.x - 1.0, r.size.y - 1.0), WHITE, false, 1.0)
	_text(fr, r.position.x, r.position.y + (r.size.y - fr.get_height(12.0)) * 0.5, label, 12.0, WHITE, r.size.x, HORIZONTAL_ALIGNMENT_CENTER)
