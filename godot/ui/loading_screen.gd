extends CanvasLayer
# Loading screen shown while the world builds on a worker thread.
# API: show_loading(title), update_progress(info), hide_loading(), status_text().

const UI = preload("res://ui/ui_theme.gd")

var _panel: Control
var _title := ""
var _stage := "Starting"
var _detail := ""
var _progress := 0.0
var _tiles_done := 0
var _tiles_total := 0
var _steps_done := 0
var _steps_total := 0


func _ready() -> void:
	layer = 40
	_panel = Control.new()
	_panel.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_panel.mouse_filter = Control.MOUSE_FILTER_STOP
	add_child(_panel)
	_panel.draw.connect(_on_draw)
	visible = false


func show_loading(title: String) -> void:
	_title = title
	_stage = "Starting"
	_detail = ""
	_progress = 0.0
	_tiles_done = 0
	_tiles_total = 0
	_steps_done = 0
	_steps_total = 0
	visible = true
	_panel.queue_redraw()


func update_progress(info: Dictionary) -> void:
	_stage = str(info.get("stage", ""))
	_detail = str(info.get("detail", ""))
	_progress = clampf(float(info.get("progress", 0.0)), 0.0, 1.0)
	_tiles_done = int(info.get("tiles_done", 0))
	_tiles_total = int(info.get("tiles_total", 0))
	_steps_done = int(info.get("steps_done", _tiles_done))
	_steps_total = int(info.get("steps_total", _tiles_total))
	_panel.queue_redraw()


func hide_loading() -> void:
	visible = false


func status_text() -> String:
	if _steps_total > 0:
		return "%s (%d of %d)" % [_stage, _steps_done, _steps_total]
	if _detail != "" and _detail != _stage:
		return "%s. %s" % [_stage, _detail]
	return _stage


func _on_draw() -> void:
	var sz: Vector2 = _panel.size
	var fd := UI.display(false)
	var fdb := UI.display(true)
	var fb := UI.body()
	var ft := UI.tabular(fb)
	_panel.draw_rect(Rect2(Vector2.ZERO, sz), UI.PAGE, true)
	var cw: float = minf(760.0, sz.x - 96.0)
	var ch := 300.0
	var card := Rect2((sz.x - cw) * 0.5, maxf(48.0, (sz.y - ch) * 0.5), cw, ch)
	UI.draw_box(_panel, card, UI.CARD, UI.RADIUS_XL, UI.BORDER, 1)
	var x := card.position.x + 36.0
	var w := card.size.x - 72.0
	UI.draw_box(_panel, Rect2(x, card.position.y + 36.0, 36.0, 4.0), UI.ACCENT, UI.RADIUS_SM)
	UI.text(_panel, fdb, x, card.position.y + 52.0, "Open World Train Sim", 30.0, UI.TEXT)
	if _title != "":
		UI.text(_panel, fd, x, card.position.y + 96.0, _title, 19.0, UI.MUTED, w)
	var line := status_text()
	UI.text(_panel, fb, x, card.position.y + 148.0, line, 14.0, UI.TEXT, w - 70.0)
	UI.text(_panel, ft, x, card.position.y + 148.0, "%d %%" % int(round(_progress * 100.0)), 14.0, UI.MUTED, w, HORIZONTAL_ALIGNMENT_RIGHT)
	var bar := Rect2(x, card.position.y + 182.0, w, 10.0)
	UI.draw_box(_panel, bar, UI.BORDER, UI.RADIUS_SM)
	if _progress > 0.0:
		UI.draw_box(_panel, Rect2(bar.position.x, bar.position.y, maxf(bar.size.x * _progress, 6.0), bar.size.y), UI.ACCENT, UI.RADIUS_SM)
	if _detail != "" and _detail != _stage:
		UI.text(_panel, fb, x, card.position.y + 210.0, _detail, 12.5, UI.MUTED, w)
	UI.text(_panel, fb, x, card.end.y - 40.0, "The line is built on this computer while the view loads. Data already saved in the local cache is not fetched again.", 12.5, UI.MUTED, w)
