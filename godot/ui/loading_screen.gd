extends CanvasLayer
## Loading screen shown while the world builds on a worker thread.
## Shows a title, a status line, a progress bar and a spinning ring.
## API: show_loading(title), update_progress(info), hide_loading().

var _panel: Control
var _title := ""
var _stage := "Starting"
var _detail := ""
var _progress := 0.0
var _angle := 0.0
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
	set_process(false)


func show_loading(title: String) -> void:
	_title = title
	_stage = "Starting"
	_detail = ""
	_progress = 0.0
	_tiles_done = 0
	_tiles_total = 0
	_steps_done = 0
	_steps_total = 0
	_angle = 0.0
	visible = true
	set_process(true)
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
	set_process(false)


func status_text() -> String:
	if _steps_total > 0:
		return "%s (%d / %d)" % [_stage, _steps_done, _steps_total]
	if _detail != "" and _detail != _stage:
		return "%s  -  %s" % [_stage, _detail]
	return _stage


func _process(delta: float) -> void:
	_angle = fmod(_angle + delta * 5.0, TAU)
	_panel.queue_redraw()


func _on_draw() -> void:
	var sz: Vector2 = _panel.size
	var font: Font = ThemeDB.fallback_font
	_panel.draw_rect(Rect2(Vector2.ZERO, sz), Color(0.055, 0.07, 0.09, 1.0))
	# Soft top band and accent line.
	_panel.draw_rect(Rect2(0.0, 0.0, sz.x, 6.0), Color(0.24, 0.62, 0.86, 1.0))
	_panel.draw_string(font, Vector2(80.0, 150.0), "OPEN WORLD TRAIN SIM", HORIZONTAL_ALIGNMENT_LEFT, -1, 30, Color(0.86, 0.92, 0.97, 1.0))
	if _title != "":
		_panel.draw_string(font, Vector2(80.0, 196.0), _title, HORIZONTAL_ALIGNMENT_LEFT, sz.x - 160.0, 22, Color(0.62, 0.72, 0.80, 1.0))
	# Status line above the bar.
	var line := status_text()
	_panel.draw_string(font, Vector2(80.0, 340.0), line, HORIZONTAL_ALIGNMENT_LEFT, sz.x - 160.0, 20, Color(0.93, 0.95, 0.97, 1.0))
	# Progress bar.
	var bx := 80.0
	var by := 368.0
	var bw: float = maxf(100.0, sz.x - 160.0)
	var bh := 16.0
	_panel.draw_rect(Rect2(bx, by, bw, bh), Color(0.14, 0.17, 0.21, 1.0))
	_panel.draw_rect(Rect2(bx, by, bw * _progress, bh), Color(0.29, 0.70, 0.94, 1.0))
	_panel.draw_string(font, Vector2(bx + bw - 70.0, by - 12.0), "%d %%" % int(round(_progress * 100.0)), HORIZONTAL_ALIGNMENT_RIGHT, 70.0, 16, Color(0.62, 0.72, 0.80, 1.0))
	# Spinner ring below the bar.
	var c := Vector2(sz.x * 0.5, 470.0)
	for i in range(12):
		var a: float = _angle + TAU * float(i) / 12.0
		var alpha: float = 0.15 + 0.85 * float(i) / 12.0
		_panel.draw_circle(c + Vector2(cos(a), sin(a)) * 24.0, 4.5, Color(0.78, 0.90, 1.0, alpha))
