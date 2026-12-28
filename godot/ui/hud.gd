extends Control
# Train HUD drawn over the 3D view: train name, speed, speed limit, throttle
# and brake notches, reverser, traction and brake force, stopping distance,
# camera / lights / horn state and the controls line.

var state := {}
var _t := 0.0
var _font: Font

const C_TEXT := Color(0.94, 0.95, 0.97, 1.0)
const C_DIM := Color(0.66, 0.71, 0.78, 1.0)
const C_AMBER := Color(1.0, 0.70, 0.25, 1.0)
const C_RED := Color(1.0, 0.32, 0.28, 1.0)
const C_GREEN := Color(0.45, 0.90, 0.55, 1.0)


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	anchor_left = 0.0
	anchor_top = 0.0
	anchor_right = 1.0
	anchor_bottom = 1.0
	offset_left = 0.0
	offset_top = 0.0
	offset_right = 0.0
	offset_bottom = 0.0


func update_state(d: Dictionary) -> void:
	state = d
	queue_redraw()


func _process(delta: float) -> void:
	_t += delta
	if not state.is_empty():
		queue_redraw()


func _txt(pos: Vector2, s: String, fsize: int, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0) -> void:
	draw_string(_font, pos, s, align, width, fsize, col)


func _draw() -> void:
	if _font == null:
		_font = get_theme_default_font()
	if _font == null or state.is_empty():
		return
	var w: float = size.x
	var h: float = size.y

	# ---- main panel (top left) ----
	var px := 16.0
	var py := 16.0
	var pw := 390.0
	var ph := 208.0
	draw_rect(Rect2(px, py, pw, ph), Color(0.02, 0.03, 0.05, 0.74), true)
	draw_rect(Rect2(px, py, pw, ph), Color(1, 1, 1, 0.16), false, 1.0)
	draw_rect(Rect2(px, py, 4.0, ph), C_AMBER, true)

	# Title and number
	_txt(Vector2(px + 14, py + 26), str(state["name"]), 17, C_TEXT)
	_txt(Vector2(px + 14, py + 26), str(state["number"]), 14, C_DIM, HORIZONTAL_ALIGNMENT_RIGHT, pw - 28.0)

	# Speed
	var spd: float = float(state["speed_kmh"])
	var spd_txt: String = "%d" % roundi(spd)
	var big: int = 50
	_txt(Vector2(px + 12, py + 88), spd_txt, big, C_TEXT)
	var tw: float = _font.get_string_size(spd_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, big).x
	_txt(Vector2(px + 12 + tw + 8, py + 88), "km/h", 15, C_DIM)

	# Limit / speeding / auto brake (right side of the panel)
	var lim: float = float(state["limit_kmh"])
	var rx: float = px + pw - 14.0
	var rw: float = 150.0
	_txt(Vector2(rx - rw, py + 54), "SPEED LIMIT", 11, C_DIM, HORIZONTAL_ALIGNMENT_RIGHT, rw)
	_txt(Vector2(rx - rw, py + 84), "%d" % roundi(lim), 28, C_TEXT, HORIZONTAL_ALIGNMENT_RIGHT, rw - 42.0)
	_txt(Vector2(rx - rw, py + 84), "km/h", 12, C_DIM, HORIZONTAL_ALIGNMENT_RIGHT, rw)
	if bool(state["speeding"]):
		var on: bool = int(_t * 4.0) % 2 == 0
		if on:
			draw_rect(Rect2(rx - rw, py + 92, rw, 22), Color(0.75, 0.10, 0.08, 0.92), true)
			_txt(Vector2(rx - rw, py + 108), "SPEEDING", 15, Color(1, 1, 1, 1), HORIZONTAL_ALIGNMENT_RIGHT, rw - 6.0)
	elif bool(state["auto_brake"]):
		_txt(Vector2(rx - rw, py + 109), "LIMIT BRAKE", 13, C_AMBER, HORIZONTAL_ALIGNMENT_RIGHT, rw)
	else:
		var mph: float = float(state["speed_mph"])
		_txt(Vector2(rx - rw, py + 108), "%d mph" % roundi(mph), 13, C_DIM, HORIZONTAL_ALIGNMENT_RIGHT, rw)

	# Throttle bar
	var bx := px + 78.0
	var by := py + 126.0
	_txt(Vector2(px + 14, by + 10), "POWER", 11, C_DIM)
	var thr: int = int(state["throttle"])
	for i in range(8):
		var cr := Rect2(bx + i * 23.0, by, 19.0, 11.0)
		draw_rect(cr, C_AMBER if i < thr else Color(1, 1, 1, 0.10), true)
	_txt(Vector2(bx + 8 * 23.0 + 6.0, by + 10), "N%d" % thr, 12, C_AMBER)

	# Brake bar
	by += 18.0
	_txt(Vector2(px + 14, by + 10), "BRAKE", 11, C_DIM)
	var brk: int = int(state["brake"])
	for i in range(5):
		var cr := Rect2(bx + i * 23.0, by, 19.0, 11.0)
		draw_rect(cr, C_RED if i < brk else Color(1, 1, 1, 0.10), true)
	_txt(Vector2(bx + 5 * 23.0 + 6.0, by + 10), "B%d" % brk if brk < 5 else "EMERG", 12, C_RED if brk > 0 else C_DIM)

	# Reverser + horn + lights + camera
	_txt(Vector2(px + 14, by + 30), "REV %s" % str(state["reverser"]), 12, C_TEXT)
	var flags: String = ""
	if bool(state["horn"]):
		flags += "HORN  "
	if bool(state["lights"]):
		flags += "LIGHTS  "
	flags += "CAM %s" % str(state["camera"]).to_upper()
	_txt(Vector2(px + 14, by + 30), flags, 12, C_DIM, HORIZONTAL_ALIGNMENT_RIGHT, pw - 28.0)

	# Info line: power, brake force, stop distance
	var tn: float = float(state["traction_kn"])
	var bn: float = float(state["brake_kn"])
	var sm: float = float(state["stop_m"])
	var stop_txt: String = "STOP IN %d m" % roundi(sm) if sm >= 0.0 else "BRAKE NOT SET"
	var info_txt: String = "PULL %d kN   BRAKE %d kN   %s" % [roundi(tn), roundi(bn), stop_txt]
	_txt(Vector2(px + 14, py + ph - 22), info_txt, 12, C_DIM)

	# Speed against limit bar along the bottom of the panel
	var bar := Rect2(px + 14, py + ph - 12, pw - 28, 5)
	draw_rect(bar, Color(1, 1, 1, 0.12), true)
	var ratio: float = clampf(spd / maxf(10.0, lim), 0.0, 1.0)
	var col: Color = C_GREEN
	if spd > lim:
		col = C_RED
	elif spd > lim * 0.9:
		col = C_AMBER
	draw_rect(Rect2(bar.position.x, bar.position.y, bar.size.x * ratio, bar.size.y), col, true)

	# ---- controls line (bottom) ----
	var help_h := 30.0
	var hx := 16.0
	var hy := h - help_h - 12.0
	draw_rect(Rect2(hx, hy, w - 32.0, help_h), Color(0.02, 0.03, 0.05, 0.72), true)
	draw_rect(Rect2(hx, hy, w - 32.0, help_h), Color(1, 1, 1, 0.14), false, 1.0)
	var help: String = "W / S  throttle up / down     D  brake apply     A  brake release     R  reverser     Space  horn     E  emergency     H  lights     C  camera     1 cab   2 chase   3 side"
	_txt(Vector2(hx, hy + 20), help, 13, C_DIM, HORIZONTAL_ALIGNMENT_CENTER, w - 32.0)
