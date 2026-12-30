extends RefCounted
## Shared UI tokens. Colour: ui-anti-slop domain row "Safety, urgency, logistics, alerts"
## (clay #B45309). Type: category row "Playful, consumer, education, gaming, e-commerce"
## (Cabinet Grotesk display, Inter body).

const FONT_DISPLAY := "res://ui/fonts/CabinetGrotesk-Medium.ttf"
const FONT_DISPLAY_BOLD := "res://ui/fonts/CabinetGrotesk-Bold.ttf"
const FONT_BODY := "res://ui/fonts/Inter-Regular.ttf"

const PAGE := Color("f8fafc")
const CARD := Color("ffffff")
const BORDER := Color("e2e8f0")
const BORDER_STRONG := Color("64748b")
const TEXT := Color("0f172a")
const MUTED := Color("475569")
const ACCENT := Color("b45309")
const ACCENT_HOVER := Color("92400e")
const ACCENT_PRESSED := Color("78350f")
const ACCENT_SOFT := Color("fff7ed")
const ON_ACCENT := Color("ffffff")
const ERROR := Color("b91c1c")
const ERROR_SOFT := Color("fee2e2")
const DISABLED_BG := Color("e2e8f0")
const DISABLED_TEXT := Color("475569")
const OVERLAY := Color(0.06, 0.09, 0.16, 0.55)

const RADIUS_SM := 4
const RADIUS_MD := 6
const RADIUS_LG := 8
const RADIUS_XL := 12

static var _fonts := {}


static func _load(path: String) -> Font:
	if _fonts.has(path):
		return _fonts[path]
	var f: Font = null
	if FileAccess.file_exists(path):
		var ff := FontFile.new()
		if ff.load_dynamic_font(path) == OK:
			f = ff
	if f == null:
		f = ThemeDB.fallback_font
	_fonts[path] = f
	return f


static func display(bold: bool = false) -> Font:
	return _load(FONT_DISPLAY_BOLD if bold else FONT_DISPLAY)


static func body() -> Font:
	return _load(FONT_BODY)


static func tabular(src: Font) -> Font:
	var key := "tab:%s" % str(src)
	if _fonts.has(key):
		return _fonts[key]
	var fv := FontVariation.new()
	fv.base_font = src
	fv.variation_opentype = {"tnum": 1}
	_fonts[key] = fv
	return fv


static func draw_box(ci: CanvasItem, rect: Rect2, fill: Color, radius: int = 0, border: Color = Color(0, 0, 0, 0), border_w: int = 0) -> void:
	var sb := StyleBoxFlat.new()
	sb.bg_color = fill
	sb.anti_aliasing = true
	if radius > 0:
		sb.corner_radius_top_left = radius
		sb.corner_radius_top_right = radius
		sb.corner_radius_bottom_left = radius
		sb.corner_radius_bottom_right = radius
	if border_w > 0:
		sb.border_color = border
		sb.border_width_left = border_w
		sb.border_width_right = border_w
		sb.border_width_top = border_w
		sb.border_width_bottom = border_w
	sb.draw(ci.get_canvas_item(), rect)


static func text(ci: CanvasItem, font: Font, x: float, y_top: float, s: String, fsize: float, col: Color, width: float = -1.0, align: int = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	ci.draw_string(font, Vector2(x, y_top + font.get_ascent(fsize)), s, align, width, int(round(fsize)), col)


static func text_mid(ci: CanvasItem, font: Font, x: float, cy: float, s: String, fsize: float, col: Color, width: float = -1.0, align: int = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	var y := cy + (font.get_ascent(fsize) - font.get_descent(fsize)) * 0.5
	ci.draw_string(font, Vector2(x, y), s, align, width, int(round(fsize)), col)
