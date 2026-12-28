extends Control
# Cab readout bar from the cab description (label, unit, value, colour). Shown
# at the bottom of the screen in cab view, above the controls line.

var _readouts: Array = []
var _vals := {}
var _font: Font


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
	visible = false


func setup(cab_info: Dictionary) -> void:
	_readouts = cab_info.get("readouts", [])


func update_values(vals: Dictionary) -> void:
	_vals = vals
	if visible:
		queue_redraw()


func _draw() -> void:
	if _font == null:
		_font = get_theme_default_font()
	if _font == null or _readouts.is_empty():
		return
	var w: float = size.x
	var h: float = size.y
	var y0: float = h - 30.0 - 12.0 - 58.0
	var x0 := 16.0
	var iw: float = w - 32.0
	draw_rect(Rect2(x0, y0, iw, 58.0), Color(0.02, 0.03, 0.05, 0.72), true)
	draw_rect(Rect2(x0, y0, iw, 58.0), Color(1, 1, 1, 0.14), false, 1.0)
	for r in _readouts:
		var rd: Dictionary = r
		var cx: float = x0 + float(rd["x"]) / 100.0 * iw
		var cw: float = float(rd["width"]) / 100.0 * iw
		var col: Color = rd["color"]
		draw_string(_font, Vector2(cx + 6.0, y0 + 17.0), str(rd["label"]), HORIZONTAL_ALIGNMENT_LEFT, cw - 6.0, 11, Color(col.r, col.g, col.b, 0.78))
		var v: String = str(_vals.get(int(rd["value"]), "--"))
		var unit: String = str(rd["unit"])
		var txt: String = v if unit == "" else v + " " + unit
		draw_string(_font, Vector2(cx + 6.0, y0 + 44.0), txt, HORIZONTAL_ALIGNMENT_LEFT, cw + 20.0, 21, col)
