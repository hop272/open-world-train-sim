extends Control
## Stations tab of the Options screen.
## Shows the station plugin index as cards (preview, name, author, version,
## licence, stations covered, game version check) with Install, Update,
## Switch on / Switch off and Remove. The index comes from one fixed URL plus
## any extra index URLs added here. Everything lives in the user data folder.

signal back_requested
signal general_requested
signal state_changed

const StationPlugin = preload("res://station_plugins/station_plugin.gd")
const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

const BG := Color(0.941, 0.941, 0.941)
const LIST_BG := Color(1.0, 1.0, 1.0)
const BUTTON := Color(0.882, 0.882, 0.882)
const BUTTON_HOVER := Color(0.898, 0.945, 0.984)
const SELECTED := Color(0.0, 0.471, 0.843)
const TEXT_MAIN := Color(0.0, 0.0, 0.0)
const TEXT_DIM := Color(0.35, 0.35, 0.35)
const TEXT_ERROR := Color(0.75, 0.0, 0.0)
const BORDER := Color(0.49, 0.49, 0.49)
const BUTTON_BORDER := Color(0.678, 0.678, 0.678)
const FIELD_BORDER := Color(0.50, 0.62, 0.75)
const WHITE := Color(1.0, 1.0, 1.0)

const CARD_H := 184.0
const CARD_GAP := 12.0
const PREVIEW_SZ := 148.0
const BTN_W := 86.0
const BTN_H := 26.0

var menu = null
var store = null
var _regular: Font = null
var _bold: Font = null
var _cards: Array = []
var _scroll := 0.0
var _hover := ""
var _message := ""
var _search_edit: LineEdit = null
var _url_edit: LineEdit = null
var _search_text := ""
var _init_refresh_done := false
var _poll_t := 0.0
var _last_sig := ""
var _selected := 0


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	focus_mode = Control.FOCUS_NONE
	visible = false
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_regular = _load_font(FONT_REGULAR)
	_bold = _load_font(FONT_BOLD)
	if not resized.is_connected(_layout_edits):
		resized.connect(_layout_edits)
	_build_edits()
	_layout_edits()


func setup(p_menu, p_store) -> void:
	menu = p_menu
	if store != p_store:
		store = p_store
		_init_refresh_done = false
		_last_sig = ""
		_message = ""
	_build_edits()


func _load_font(path: String) -> Font:
	if ResourceLoader.exists(path):
		var res = ResourceLoader.load(path)
		if res is Font:
			return res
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
	var fb: Font = ThemeDB.fallback_font
	if fb != null:
		return fb
	return get_theme_default_font()


func _build_edits() -> void:
	if _search_edit != null or not is_inside_tree():
		return
	_search_edit = LineEdit.new()
	_search_edit.name = "StationSearch"
	_search_edit.placeholder_text = "Search name, station or author"
	_search_edit.max_length = 80
	_search_edit.add_theme_font_size_override("font_size", 13)
	_search_edit.text_changed.connect(_on_search_changed)
	_search_edit.text_submitted.connect(_on_search_submitted)
	add_child(_search_edit)
	_url_edit = LineEdit.new()
	_url_edit.name = "StationIndexUrl"
	_url_edit.placeholder_text = "Add index URL: https://... or file:///... or a full folder path"
	_url_edit.max_length = 400
	_url_edit.add_theme_font_size_override("font_size", 13)
	_url_edit.text_submitted.connect(_on_url_submitted)
	add_child(_url_edit)
	_search_edit.visible = visible
	_url_edit.visible = visible
	_layout_edits()


func set_active(on: bool) -> void:
	visible = on
	mouse_filter = Control.MOUSE_FILTER_STOP if on else Control.MOUSE_FILTER_IGNORE
	_build_edits()
	if _search_edit != null:
		_search_edit.visible = on
	if _url_edit != null:
		_url_edit.visible = on
	if on:
		_layout_edits()
		if store != null and not _init_refresh_done:
			_init_refresh_done = true
			store.refresh_all()
		_last_sig = ""
		_reload_cards()
		set_process(true)
	else:
		_release_edits()
		set_process(false)
	queue_redraw()


func _process(delta: float) -> void:
	if not visible or store == null:
		return
	store.poll()
	_poll_t += delta
	if _poll_t < 0.2:
		return
	_poll_t = 0.0
	if _signature() != _last_sig:
		_reload_cards()
		queue_redraw()


func _signature() -> String:
	if store == null:
		return ""
	var parts: Array = [str(store.refreshing), str(store.status_message), str(store.catalog.size()), str(store.local_plugins.size()), str(store.local_errors.size()), str(store.index_notes.size())]
	for id in store.local_plugins.keys():
		parts.append("%s=%s" % [str(id), str(store.local_plugins[id].get("version", ""))])
	for id in store.installing.keys():
		parts.append("busy:%s=%s" % [str(id), str(store.installing[id])])
	var en: Array = store.state.get("enabled", [])
	for id in en:
		parts.append("on:%s" % str(id))
	return "|".join(parts)


func _reload_cards() -> void:
	if store == null:
		_cards = []
		return
	store.poll()
	var all: Array = store.entries()
	var q := _search_text.strip_edges().to_lower()
	_cards = []
	for c in all:
		if q != "":
			var names: Array = c.get("stations", [])
			var hay := (str(c.get("name", "")) + " " + str(c.get("author", "")) + " " + str(c.get("id", "")) + " " + " ".join(names)).to_lower()
			if hay.find(q) < 0:
				continue
		_cards.append(c)
	_selected = clampi(_selected, 0, maxi(0, _cards.size() - 1))
	_scroll = float(clampi(_cur_row(), 0, _max_row())) * (CARD_H + CARD_GAP)
	_last_sig = _signature()


func _row_count() -> int:
	return int(ceil(float(_cards.size()) / 2.0))


func _max_row() -> int:
	return maxi(0, _row_count() - 2)


func _cur_row() -> int:
	return int(round(_scroll / (CARD_H + CARD_GAP)))


func _set_row(r: int) -> void:
	_scroll = float(clampi(r, 0, _max_row())) * (CARD_H + CARD_GAP)


func _geom() -> Dictionary:
	var vw := size.x if size.x > 32.0 else 1280.0
	var vh := size.y if size.y > 32.0 else 720.0
	var pw: float = minf(1220.0, vw - 24.0)
	var ph: float = minf(664.0, vh - 20.0)
	var p := Rect2((vw - pw) * 0.5, (vh - ph) * 0.5, pw, ph)
	var tabs := [
		Rect2(p.position.x + 18.0, p.position.y + 34.0, 110.0, 24.0),
		Rect2(p.position.x + 18.0 + 114.0, p.position.y + 34.0, 110.0, 24.0),
	]
	var refresh := Rect2(p.end.x - 18.0 - 90.0, p.position.y + 68.0, 90.0, 26.0)
	var extra_urls: Array = store.state.get("extra_index_urls", []) if store != null else []
	var clear_extra := Rect2(refresh.position.x - 8.0 - 96.0, refresh.position.y, 96.0, 26.0) if not extra_urls.is_empty() else Rect2(0.0, 0.0, 0.0, 0.0)
	return {
		"vw": vw, "vh": vh, "panel": p, "tabs": tabs,
		"search": Rect2(p.position.x + 18.0, p.position.y + 68.0, 320.0, 26.0),
		"refresh": refresh, "clear_extra": clear_extra,
		"url": Rect2(p.position.x + 18.0, p.position.y + 100.0, p.size.x - 36.0 - 82.0 - 8.0, 26.0),
		"add": Rect2(p.end.x - 18.0 - 82.0, p.position.y + 100.0, 82.0, 26.0),
		"cards": Rect2(p.position.x + 18.0, p.position.y + 178.0, p.size.x - 36.0, p.end.y - 14.0 - 28.0 - 10.0 - (p.position.y + 178.0)),
		"back": Rect2(p.end.x - 18.0 - 88.0, p.end.y - 14.0 - 28.0, 88.0, 28.0),
		"status_y": p.position.y + 134.0,
		"notes_y": p.position.y + 152.0,
	}


func _layout_edits() -> void:
	if _search_edit == null or _url_edit == null:
		return
	var g := _geom()
	_search_edit.position = (g["search"] as Rect2).position
	_search_edit.size = (g["search"] as Rect2).size
	_url_edit.position = (g["url"] as Rect2).position
	_url_edit.size = (g["url"] as Rect2).size


func _card_rects(g: Dictionary) -> Array:
	var area: Rect2 = g["cards"]
	var cw: float = (area.size.x - CARD_GAP) * 0.5
	var out: Array = []
	for i in range(_cards.size()):
		var col := i % 2
		var row := i / 2
		out.append(Rect2(area.position.x + float(col) * (cw + CARD_GAP), area.position.y + float(row) * (CARD_H + CARD_GAP) - _scroll, cw, CARD_H))
	return out


func _card_buttons(card: Dictionary) -> Array:
	var out: Array = []
	if str(card.get("busy", "")) != "":
		return out
	var installed := bool(card.get("installed", false))
	var compat := bool(card.get("compatible", false))
	var enabled := bool(card.get("enabled", false))
	if not installed and compat:
		out.append({"id": "install", "label": "Install"})
	if installed and bool(card.get("update_available", false)) and compat:
		out.append({"id": "update", "label": "Update"})
	if enabled:
		out.append({"id": "toggle", "label": "Switch off"})
	elif compat:
		out.append({"id": "toggle", "label": "Switch on"})
	if installed:
		out.append({"id": "remove", "label": "Remove"})
	return out


func _button_rect(card_r: Rect2, btn_index: int) -> Rect2:
	var tx := card_r.position.x + PREVIEW_SZ + 16.0
	var by := card_r.position.y + CARD_H - 10.0 - BTN_H
	return Rect2(tx + float(btn_index) * (BTN_W + 6.0), by, BTN_W, BTN_H)


func _hover_id(pos: Vector2) -> String:
	if not visible:
		return ""
	var g := _geom()
	var tabs: Array = g["tabs"]
	for i in range(tabs.size()):
		if (tabs[i] as Rect2).has_point(pos):
			return "tab:%d" % i
	if (g["refresh"] as Rect2).has_point(pos):
		return "btn:refresh"
	if (g["clear_extra"] as Rect2).size.x > 0.0 and (g["clear_extra"] as Rect2).has_point(pos):
		return "btn:clear_extra"
	if (g["add"] as Rect2).has_point(pos):
		return "btn:add"
	if (g["back"] as Rect2).has_point(pos):
		return "btn:back"
	var area: Rect2 = g["cards"]
	if not area.has_point(pos):
		return ""
	var rs := _card_rects(g)
	for i in range(rs.size()):
		var r: Rect2 = rs[i]
		if r.position.y < area.position.y - 0.5 or r.end.y > area.end.y + 0.5:
			continue
		if not r.has_point(pos):
			continue
		var btns := _card_buttons(_cards[i])
		for bi in range(btns.size()):
			if _button_rect(r, bi).has_point(pos):
				return "card:%d:%s" % [i, str(btns[bi]["id"])]
		return "card:%d" % i
	return ""


func _gui_input(event: InputEvent) -> void:
	if not visible:
		return
	if event is InputEventMouseMotion:
		var h := _hover_id((event as InputEventMouseMotion).position)
		if h != _hover:
			_hover = h
			queue_redraw()
	elif event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP and mb.pressed:
			_set_row(_cur_row() - 1)
			queue_redraw()
			accept_event()
			return
		if mb.button_index == MOUSE_BUTTON_WHEEL_DOWN and mb.pressed:
			_set_row(_cur_row() + 1)
			queue_redraw()
			accept_event()
			return
		if mb.button_index == MOUSE_BUTTON_LEFT and mb.pressed:
			handle_click(mb.position)
			accept_event()


func handle_click(pos: Vector2) -> void:
	if not visible or store == null:
		return
	var g := _geom()
	var tabs: Array = g["tabs"]
	for i in range(tabs.size()):
		if (tabs[i] as Rect2).has_point(pos):
			if i == 0:
				_release_edits()
				general_requested.emit()
			return
	if (g["refresh"] as Rect2).has_point(pos):
		_release_edits()
		_message = ""
		store.refresh_all()
		_last_sig = ""
		_reload_cards()
		queue_redraw()
		return
	if (g["add"] as Rect2).has_point(pos):
		_on_add_pressed()
		return
	var ce: Rect2 = g["clear_extra"]
	if ce.size.x > 0.0 and ce.has_point(pos):
		_release_edits()
		_message = ""
		store.clear_extra_index_urls()
		_last_sig = ""
		_reload_cards()
		queue_redraw()
		return
	if (g["back"] as Rect2).has_point(pos):
		_release_edits()
		back_requested.emit()
		return
	var area: Rect2 = g["cards"]
	if not area.has_point(pos):
		return
	var rs := _card_rects(g)
	for i in range(rs.size()):
		var r: Rect2 = rs[i]
		if r.position.y < area.position.y - 0.5 or r.end.y > area.end.y + 0.5:
			continue
		if not r.has_point(pos):
			continue
		_selected = i
		_release_edits()
		var btns := _card_buttons(_cards[i])
		for bi in range(btns.size()):
			if _button_rect(r, bi).has_point(pos):
				_do_action(i, str(btns[bi]["id"]))
				return
		queue_redraw()
		return


func _do_action(card_index: int, bid: String) -> void:
	if store == null or card_index < 0 or card_index >= _cards.size():
		return
	var card: Dictionary = _cards[card_index]
	var id := str(card.get("id", ""))
	_message = ""
	match bid:
		"install", "update":
			var res: Dictionary = store.install(id)
			if not bool(res.get("ok", false)):
				_message = str(res.get("error", ""))
		"toggle":
			var on := not bool(card.get("enabled", false))
			var res2: Dictionary = store.set_enabled(id, on)
			if not bool(res2.get("ok", false)):
				_message = str(res2.get("error", ""))
			state_changed.emit()
		"remove":
			store.remove(id)
			state_changed.emit()
	_release_edits()
	_last_sig = ""
	_reload_cards()
	queue_redraw()


func _primary_action(card_index: int) -> void:
	if card_index < 0 or card_index >= _cards.size():
		return
	var btns := _card_buttons(_cards[card_index])
	if btns.is_empty():
		return
	for want in ["update", "install", "toggle", "remove"]:
		for b in btns:
			if str(b["id"]) == want:
				_do_action(card_index, want)
				return


func _release_edits() -> void:
	if _search_edit != null:
		_search_edit.release_focus()
	if _url_edit != null:
		_url_edit.release_focus()


func _on_search_changed(new_text: String) -> void:
	_search_text = new_text
	_set_row(0)
	_reload_cards()
	queue_redraw()


func _on_search_submitted(_t: String) -> void:
	_release_edits()
	queue_redraw()


func _on_url_submitted(_t: String) -> void:
	_on_add_pressed()


func _on_add_pressed() -> void:
	if store == null or _url_edit == null:
		return
	var u := _url_edit.text.strip_edges()
	if u == "":
		_message = "Type an index URL first, for example https://... or file:///path/index.json"
		queue_redraw()
		return
	var err: String = str(store.add_index_url(u))
	if err != "":
		_message = err
	else:
		_url_edit.text = ""
		_message = ""
		_last_sig = ""
		_reload_cards()
	_release_edits()
	queue_redraw()


func handle_key(event: InputEventKey) -> bool:
	if not visible or store == null:
		return false
	if _search_edit != null and _search_edit.has_focus():
		if event.keycode == KEY_ESCAPE or event.keycode == KEY_ENTER or event.keycode == KEY_KP_ENTER:
			_search_edit.release_focus()
			return true
		return false
	if _url_edit != null and _url_edit.has_focus():
		if event.keycode == KEY_ESCAPE:
			_url_edit.release_focus()
			return true
		return false
	match event.keycode:
		KEY_ESCAPE:
			back_requested.emit()
			return true
		KEY_UP:
			_set_row(_cur_row() - 1)
			_selected = maxi(0, _selected - 2)
			queue_redraw()
			return true
		KEY_DOWN:
			_set_row(_cur_row() + 1)
			_selected = mini(maxi(0, _cards.size() - 1), _selected + 2)
			queue_redraw()
			return true
		KEY_LEFT:
			_selected = maxi(0, _selected - 1)
			queue_redraw()
			return true
		KEY_RIGHT:
			_selected = mini(maxi(0, _cards.size() - 1), _selected + 1)
			queue_redraw()
			return true
		KEY_ENTER, KEY_KP_ENTER, KEY_SPACE:
			_primary_action(_selected)
			return true
		KEY_R:
			_release_edits()
			_message = ""
			store.refresh_all()
			_last_sig = ""
			_reload_cards()
			queue_redraw()
			return true
	return false


# ---------------------------------------------------------------- proof helpers

func current_cards() -> Array:
	return _cards


func geom() -> Dictionary:
	return _geom()


func set_search_text(t: String) -> void:
	_search_text = t
	if _search_edit != null:
		_search_edit.text = t
	_set_row(0)
	_reload_cards()
	queue_redraw()


func scroll_to_card(card_index: int) -> void:
	var row := card_index / 2
	var r := _cur_row()
	if row < r or row >= r + 2:
		_set_row(row)
	queue_redraw()


func button_rect_for(card_index: int, bid: String) -> Rect2:
	var g := _geom()
	var rs := _card_rects(g)
	if card_index < 0 or card_index >= rs.size() or card_index >= _cards.size():
		return Rect2()
	var btns := _card_buttons(_cards[card_index])
	for bi in range(btns.size()):
		if str(btns[bi]["id"]) == bid:
			return _button_rect(rs[card_index], bi)
	return Rect2()


func card_index_of(plugin_id: String) -> int:
	for i in range(_cards.size()):
		if str(_cards[i].get("id", "")) == plugin_id:
			return i
	return -1


# ---------------------------------------------------------------- drawing

func _str(font: Font, x: float, top_y: float, text: String, sz: float, color: Color, max_w: float = -1.0, align: int = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	if font == null or text == "":
		return
	var t := text
	if max_w > 0.0 and align == HORIZONTAL_ALIGNMENT_LEFT:
		t = _clip(font, t, sz, max_w)
	draw_string(font, Vector2(x, top_y + font.get_ascent(sz)), t, align, max_w, sz, color)


func _clip(font: Font, text: String, sz: float, max_w: float) -> String:
	if max_w <= 0.0 or font.get_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, -1.0, sz).x <= max_w:
		return text
	var lo := 0
	var hi := text.length()
	while lo < hi:
		var mid := (lo + hi + 1) / 2
		var cand := text.substr(0, mid) + "..."
		if font.get_string_size(cand, HORIZONTAL_ALIGNMENT_LEFT, -1.0, sz).x <= max_w:
			lo = mid
		else:
			hi = mid - 1
	return text.substr(0, lo) + "..."


func _draw_control(r: Rect2, fill: Color, border: Color) -> void:
	draw_rect(r, fill, true)
	draw_rect(r, border, false, 1.0)


func _draw() -> void:
	if not visible:
		return
	var g := _geom()
	var p: Rect2 = g["panel"]
	var fb := _f(true)
	var fr := _f(false)
	draw_rect(Rect2(0.0, 0.0, float(g["vw"]), float(g["vh"])), Color(0.0, 0.0, 0.0, 0.32), true)
	_draw_control(p, BG, BORDER)
	_str(fb, p.position.x + 18.0, p.position.y + 10.0, "Options", 17.0, TEXT_MAIN)
	var tabs: Array = g["tabs"]
	for i in range(tabs.size()):
		var tr: Rect2 = tabs[i]
		var sel := i == 1
		var hov := _hover == ("tab:%d" % i)
		_draw_control(tr, SELECTED if sel else (BUTTON_HOVER if hov else BUTTON), BUTTON_BORDER)
		_str(fb, tr.position.x, tr.position.y + (tr.size.y - 16.0) * 0.5, "General" if i == 0 else "Stations", 12.0, WHITE if sel else TEXT_MAIN, tr.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	var rr: Rect2 = g["refresh"]
	var refreshing: bool = store != null and bool(store.refreshing)
	_draw_control(rr, BUTTON_HOVER if _hover == "btn:refresh" else BUTTON, BUTTON_BORDER)
	_str(fr, rr.position.x, rr.position.y + (rr.size.y - 16.0) * 0.5, "Refreshing..." if refreshing else "Refresh", 11.5, TEXT_MAIN, rr.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	var ar: Rect2 = g["add"]
	_draw_control(ar, BUTTON_HOVER if _hover == "btn:add" else BUTTON, BUTTON_BORDER)
	_str(fr, ar.position.x, ar.position.y + (ar.size.y - 16.0) * 0.5, "Add URL", 11.5, TEXT_MAIN, ar.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	var cer: Rect2 = g["clear_extra"]
	if cer.size.x > 0.0:
		_draw_control(cer, BUTTON_HOVER if _hover == "btn:clear_extra" else BUTTON, BUTTON_BORDER)
		_str(fr, cer.position.x, cer.position.y + (cer.size.y - 16.0) * 0.5, "Clear extras", 11.5, TEXT_MAIN, cer.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	var status := _message
	if status == "" and store != null:
		status = store.status_message
	_str(fr, p.position.x + 18.0, float(g["status_y"]), status, 11.0, TEXT_ERROR if _message != "" else TEXT_DIM, p.size.x - 36.0)
	if store != null and not store.index_notes.is_empty():
		_str(fr, p.position.x + 18.0, float(g["notes_y"]), "Index notes: " + " | ".join(store.index_notes), 9.8, TEXT_DIM, p.size.x - 36.0)
	elif store != null and not store.local_errors.is_empty():
		var e0: Dictionary = store.local_errors[0]
		var em := "%s: %s" % [str(e0.get("source", "")).get_file(), "; ".join(e0.get("errors", []))]
		_str(fr, p.position.x + 18.0, float(g["notes_y"]), "Skipped local plugin: " + em, 9.8, TEXT_ERROR, p.size.x - 36.0)
	var area: Rect2 = g["cards"]
	if _cards.is_empty():
		var msg := "No station plugins found. Press Refresh, or Add URL, or put a plugin folder or zip in the stations folder on this computer."
		if refreshing:
			msg = "Reading the station index..."
		draw_multiline_string(fr, Vector2(area.position.x + 6.0, area.position.y + 30.0 + fr.get_ascent(13.0)), msg, HORIZONTAL_ALIGNMENT_LEFT, area.size.x - 12.0, 13.0, -1, TEXT_DIM)
	var rs := _card_rects(g)
	for i in range(rs.size()):
		var cr: Rect2 = rs[i]
		if cr.position.y < area.position.y - 0.5 or cr.end.y > area.end.y + 0.5:
			continue
		_draw_card(fr, fb, i, cr)
	if _max_row() > 0:
		var rows := _row_count()
		var bar_h: float = maxf(26.0, area.size.y * 2.0 / float(rows))
		var bar_y: float = area.position.y + (area.size.y - bar_h) * (float(_cur_row()) / float(_max_row()))
		draw_rect(Rect2(area.end.x + 5.0, area.position.y, 4.0, area.size.y), Color(0.0, 0.0, 0.0, 0.08), true)
		draw_rect(Rect2(area.end.x + 5.0, bar_y, 4.0, bar_h), Color(0.35, 0.35, 0.35, 0.8), true)
	var br: Rect2 = g["back"]
	_draw_control(br, BUTTON_HOVER if _hover == "btn:back" else BUTTON, BUTTON_BORDER)
	_str(fr, br.position.x, br.position.y + (br.size.y - 18.0) * 0.5, "Back", 13.0, TEXT_MAIN, br.size.x, HORIZONTAL_ALIGNMENT_CENTER)
	if store != null:
		var cs: Dictionary = store.cache_stats()
		var line := "Cache: %.1f MB of %.0f MB limit, %d plugin(s) installed, %d shown.  Folder: %s" % [float(cs["bytes"]) / 1048576.0, float(cs["limit_bytes"]) / 1048576.0, int(cs["installed"]), _cards.size(), store.root_dir]
		_str(fr, p.position.x + 18.0, br.position.y + (br.size.y - 16.0) * 0.5, line, 10.0, TEXT_DIM, p.size.x - 36.0 - 100.0)


func _draw_card(fr: Font, fb: Font, i: int, cr: Rect2) -> void:
	var card: Dictionary = _cards[i]
	_draw_control(cr, LIST_BG, FIELD_BORDER if i == _selected else BUTTON_BORDER)
	var px := cr.position.x + 8.0
	var py := cr.position.y + 8.0
	var tex: Texture2D = store.preview_texture(card) if store != null else null
	draw_rect(Rect2(px, py, PREVIEW_SZ, PREVIEW_SZ), Color(0.92, 0.93, 0.95), true)
	if tex != null:
		var ts := tex.get_size()
		if ts.x > 0.0 and ts.y > 0.0:
			var sc: float = minf(PREVIEW_SZ / ts.x, PREVIEW_SZ / ts.y)
			var ds := ts * sc
			var dr := Rect2(px + (PREVIEW_SZ - ds.x) * 0.5, py + (PREVIEW_SZ - ds.y) * 0.5, ds.x, ds.y)
			draw_texture_rect(tex, dr, false)
	else:
		_str(fr, px, py + PREVIEW_SZ * 0.5 - 8.0, "No preview", 10.0, TEXT_DIM, PREVIEW_SZ, HORIZONTAL_ALIGNMENT_CENTER)
	var tx := cr.position.x + PREVIEW_SZ + 16.0
	var tw := cr.end.x - 10.0 - tx
	var top := cr.position.y + 8.0
	_str(fb, tx, top, str(card.get("name", "")), 13.5, TEXT_MAIN, tw - 56.0)
	_str(fr, tx + tw - 56.0, top + 2.0, "v" + str(card.get("version", "")), 10.5, TEXT_DIM, 56.0, HORIZONTAL_ALIGNMENT_RIGHT)
	_str(fr, tx, top + 22.0, "by " + str(card.get("author", "")), 10.5, TEXT_DIM, tw)
	_str(fr, tx, top + 38.0, "Licence: " + str(card.get("licence", "")), 10.0, TEXT_DIM, tw)
	var st_names: Array = card.get("stations", [])
	_str(fr, tx, top + 54.0, "Stations: " + ", ".join(st_names), 10.5, TEXT_MAIN, tw)
	var compat := bool(card.get("compatible", false))
	var compat_txt := ""
	if compat:
		compat_txt = "Works with this game (needs %s; game is %s)" % [str(card.get("game_version", "")), StationPlugin.game_version()]
	else:
		compat_txt = "Not compatible: %s" % str(card.get("compatible_note", ""))
	_str(fr, tx, top + 70.0, compat_txt, 9.8, Color(0.10, 0.45, 0.15) if compat else TEXT_ERROR, tw)
	var state_txt := ""
	var state_col := TEXT_DIM
	var installed := bool(card.get("installed", false))
	var enabled := bool(card.get("enabled", false))
	var busy := str(card.get("busy", ""))
	if busy != "":
		state_txt = busy + "..."
		state_col = SELECTED
	elif enabled and installed:
		state_txt = "Installed v%s - switched on (used on the next route load)" % str(card.get("installed_version", ""))
		state_col = Color(0.0, 0.42, 0.72)
	elif enabled and not installed:
		state_txt = "Switched on - not installed yet (downloads when a route needs it, or press Install)"
		state_col = Color(0.0, 0.42, 0.72)
	elif installed:
		state_txt = "Installed v%s - switched off (the normal station is drawn)" % str(card.get("installed_version", ""))
		state_col = TEXT_MAIN
	else:
		state_txt = "Not installed - the game draws the normal station"
		state_col = TEXT_DIM
	if bool(card.get("local_only", false)) and busy == "":
		state_txt = "Local plugin - " + state_txt
	_str(fr, tx, top + 86.0, state_txt, 10.0, state_col, tw)
	var desc := str(card.get("description", ""))
	if desc == "":
		desc = "Source: " + str(card.get("engine", ""))
	_str(fr, tx, top + 102.0, desc, 9.5, TEXT_DIM, tw)
	var btns := _card_buttons(card)
	for bi in range(btns.size()):
		var br := _button_rect(cr, bi)
		var bid := str(btns[bi]["id"])
		var hov := _hover == ("card:%d:%s" % [i, bid])
		_draw_control(br, BUTTON_HOVER if hov else BUTTON, BUTTON_BORDER)
		_str(fr, br.position.x, br.position.y + (br.size.y - 16.0) * 0.5, str(btns[bi]["label"]), 11.5, TEXT_MAIN, br.size.x, HORIZONTAL_ALIGNMENT_CENTER)
