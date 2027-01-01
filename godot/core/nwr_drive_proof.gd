extends RefCounted
# NWR drive proof (OW_DRIVE_PROOF=<dir>, OW_NWR_ZIP=<zip>): plan Stirling - Dunblane
# from NWR links, start driving from the map route start, hold full power from
# standstill and log thrust, resistance, brake force, net force and speed each
# second for 20 s, then brake to a stop. Saves frames when OW_DRIVE_NO_SHOTS is
# not set. Delete the output folder and temp files after the run.

var failed := false
var dir := ""
var shots := 0
var zip := ""
var no_shots := false
var frames_only := false

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[DRIVE_PROOF] FAIL: %s" % note)


func _rss_mb() -> float:
	var f := FileAccess.open("/proc/self/status", FileAccess.READ)
	if f == null:
		return 0.0
	while not f.eof_reached():
		var l := f.get_line()
		if l.begins_with("VmRSS:"):
			var parts := l.split(" ", false)
			if parts.size() >= 2:
				return float(parts[1]) / 1024.0
	return 0.0


func _shot(host, fname: String) -> void:
	if no_shots:
		return
	if frames_only and not fname.begins_with("06_") and not fname.begins_with("07_") and not fname.begins_with("08_") and not fname.begins_with("09_"):
		return
	for i in range(2):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	await host._save(dir, fname)
	shots += 1


func _totals(session) -> Dictionary:
	var sim = session.sim
	var res := 0.0
	var grav := 0.0
	for c in range(sim.car_count()):
		res += float(sim.car_resistance_kn(c))
		grav += float(sim.car_gravity_kn(c))
	var thr := float(sim.traction_kn())
	var brk := float(sim.brake_force_kn())
	return {"thr": thr, "res": res, "brk": brk, "grav": grav, "net": thr - res - brk + grav}


func _pitch_deg(tf: Transform3D) -> float:
	return rad_to_deg(asin(clampf(tf.basis.z.y, -1.0, 1.0)))


func _rail_pitch_deg(world, path, cs: float, half: float) -> float:
	var sf: float = clampf(cs + half, 0.0, path.length)
	var sr: float = clampf(cs - half, 0.0, path.length)
	var pf: Vector3 = path.sample(sf)["pos"]
	var pr: Vector3 = path.sample(sr)["pos"]
	var dy: float = float(world.rail_level(sf)) - float(world.rail_level(sr))
	var horiz: float = Vector2(pf.x - pr.x, pf.z - pr.z).length()
	return rad_to_deg(atan2(dy, maxf(horiz, 0.001)))


func _set_train_at(session, path, lead_center_s: float, speed: float, front_offset: float) -> void:
	var sim = session.sim
	sim.set_s_front(clampf(lead_center_s + front_offset, 5.0, path.length - 5.0))
	sim.set_throttle(0)
	sim.set_brake(0)
	sim.set_reverser(0)
	sim.set_speed_mps(speed)
	for i in range(sim.car_count()):
		sim.set_car_brake_pipe_psi(i, 90.0)
		sim.set_car_brake_cyl_psi(i, 0.0)
	for i in range(sim.coupler_count()):
		sim.set_coupler_slack_m(i, 0.0)
	if sim.has_method("set_air_command"):
		sim.set_air_command(0.0)


func _run_motion_probe(session, path, world, mode: String, start_lead_s: float, speed: float, frames: int, win_c: float, win_h: float, front_offset: float) -> Dictionary:
	var sim = session.sim
	session.set_camera_mode(mode)
	if mode == "chase":
		session._snap_chase()
	else:
		session.reset_look()
	_set_train_at(session, path, start_lead_s, speed, front_offset)
	session._cam_target_init = false
	session._cam_eye_init = false
	session.refresh_view()
	session._update_camera(1.0 / 60.0)
	var prev_cam_y: float = session.cam.global_position.y
	var prev_rs: float = float(session._render_s_front)
	var tf0: Transform3D = session.rig.vehicle_transform(0)
	var prev_body_y: float = tf0.origin.y
	var prev_pitch: float = _pitch_deg(tf0)
	var prev_cstep := 0.0
	var prev_bstep := 0.0
	var prev_pstep := 0.0
	var has_prev := false
	var max_cstep := 0.0
	var max_cdev := 0.0
	var max_cjump := 0.0
	var max_bstep := 0.0
	var max_bdev := 0.0
	var max_pdeg := 0.0
	var max_pjump := 0.0
	var sum_c := 0.0
	var sum_g := 0.0
	var n := 0
	for fr in range(frames):
		session._process(1.0 / 60.0)
		var cam_y: float = session.cam.global_position.y
		var rs: float = float(session._render_s_front)
		var ds: float = rs - prev_rs
		var lead_center: float = rs - front_offset
		tf0 = session.rig.vehicle_transform(0)
		var body_y: float = tf0.origin.y
		var pitch: float = _pitch_deg(tf0)
		if ds > 0.0001 and fr > 8 and absf(lead_center - win_c) <= win_h:
			var grade: float = absf(float(world.rail_level(clampf(lead_center + 3.0, 0.0, path.length))) - float(world.rail_level(clampf(lead_center - 3.0, 0.0, path.length)))) / 6.0
			var cstep: float = absf(cam_y - prev_cam_y) / ds
			var bstep: float = absf(body_y - prev_body_y) / ds
			var pstep: float = absf(pitch - prev_pitch) / ds
			max_cstep = maxf(max_cstep, cstep)
			max_cdev = maxf(max_cdev, absf(cstep - grade))
			max_bstep = maxf(max_bstep, bstep)
			max_bdev = maxf(max_bdev, absf(bstep - grade))
			max_pdeg = maxf(max_pdeg, absf(pitch))
			if has_prev:
				max_cjump = maxf(max_cjump, absf(cstep - prev_cstep))
				max_pjump = maxf(max_pjump, absf(pstep - prev_pstep))
			prev_cstep = cstep
			prev_bstep = bstep
			prev_pstep = pstep
			has_prev = true
			sum_c += cstep
			sum_g += grade
			n += 1
		prev_cam_y = cam_y
		prev_rs = rs
		prev_body_y = body_y
		prev_pitch = pitch
	return {
		"n": n, "cam_step_max": max_cstep, "cam_step_mean": sum_c / float(maxi(1, n)),
		"cam_dev_max": max_cdev, "cam_jump_max": max_cjump, "body_step_max": max_bstep,
		"body_dev_max": max_bdev, "pitch_deg_max": max_pdeg, "pitch_step_jump_max": max_pjump,
		"grade_mean": sum_g / float(maxi(1, n)),
	}


func _frame_view(host, session, path, lead_s: float, front_offset: float, mode: String, tag: String, fname: String) -> void:
	session.set_camera_mode(mode)
	if mode == "chase":
		session._snap_chase()
	else:
		session.reset_look()
	_set_train_at(session, path, lead_s, 0.0, front_offset)
	session._cam_target_init = false
	session._cam_eye_init = false
	session.refresh_view()
	session._update_camera(1.0 / 60.0)
	var eye: Vector3 = session.cam.global_position
	var fwd: Vector3 = -session.cam.global_transform.basis.z
	var up: Vector3 = session.cam.global_transform.basis.y
	print("[PITCH_PROOF] frame %s %s s=%.2f cam=(%.4f,%.4f,%.4f) fwd=(%.5f,%.5f,%.5f) up_y=%.5f" % [tag, mode, lead_s, eye.x, eye.y, eye.z, fwd.x, fwd.y, fwd.z, up.y])
	if not no_shots:
		await _shot(host, fname)


func _pitch_vibration_proof(host, world, session, path) -> void:
	var sim = session.sim
	var rig = session.rig
	var n_s: int = path.s_arr.size()
	if n_s < 220:
		_fail("path is too short for the pitch proof")
		return
	var front_offset: float = sim.get_s_front() - sim.car_s(0)
	var half_max := 0.0
	for h in rig._bogie_half:
		half_max = maxf(half_max, float(h))
	# Steepest 100 m section by along-path rail height rise.
	var best_slope := 0.0
	var best_i := 0
	for i in range(0, n_s - 100):
		var ds: float = path.s_arr[i + 100] - path.s_arr[i]
		if ds > 1.0:
			var sl: float = (path.y_arr[i + 100] - path.y_arr[i]) / ds
			if absf(sl) > absf(best_slope):
				best_slope = sl
				best_i = i
	var steep_s: float = path.s_arr[best_i + 50]
	var steep_deg: float = rad_to_deg(atan(best_slope))
	# Largest rail-height kink (a profile joint) on the route.
	var joint_kink := 0.0
	var joint_s := 0.0
	var joint_i := 1
	var top_kinks: Array = []
	for i in range(1, n_s - 1):
		var k: float = absf(path.y_arr[i + 1] - 2.0 * path.y_arr[i] + path.y_arr[i - 1])
		if k > 0.002:
			top_kinks.append([k, path.s_arr[i], i])
		if k > joint_kink:
			joint_kink = k
			joint_s = path.s_arr[i]
			joint_i = i
	print("[PITCH_PROOF] route: len=%.1f steep_s=%.2f steep_grade_pct=%.3f rail_angle_deg=%.4f joint_s=%.2f joint_i=%d kink_m=%.6f y=%.4f/%.4f/%.4f" % [path.length, steep_s, best_slope * 100.0, steep_deg, joint_s, joint_i, joint_kink, path.y_arr[joint_i - 1], path.y_arr[joint_i], path.y_arr[joint_i + 1]])
	if top_kinks.size() > 0:
		top_kinks.sort_custom(func(a, b): return float(a[0]) > float(b[0]))
		var ks := ""
		for j in range(mini(6, top_kinks.size())):
			ks += " [k=%.4f s=%.1f i=%d]" % [float(top_kinks[j][0]), float(top_kinks[j][1]), int(top_kinks[j][2])]
		print("[PITCH_PROOF] kinks>2mm=%d top:%s" % [top_kinks.size(), ks])
	if frames_only:
		var fs: float = steep_s
		var fj: float = joint_s
		if OS.get_environment("OW_PROOF_FRAME_STEEP_S") != "":
			fs = float(OS.get_environment("OW_PROOF_FRAME_STEEP_S"))
		if OS.get_environment("OW_PROOF_FRAME_JOINT_S") != "":
			fj = float(OS.get_environment("OW_PROOF_FRAME_JOINT_S"))
		var pick: String = OS.get_environment("OW_PROOF_FRAME_PICK").strip_edges()
		if pick != "joint":
			await _frame_view(host, session, path, fs, front_offset, "chase", "steep", "06_steep_chase.png")
			await _frame_view(host, session, path, fs, front_offset, "cab", "steep", "07_steep_cab.png")
		if pick != "steep":
			await _frame_view(host, session, path, fj, front_offset, "chase", "joint", "08_joint_chase.png")
			await _frame_view(host, session, path, fj, front_offset, "cab", "joint", "09_joint_cab.png")
		return
	# 1. Body pitch on the steepest part.
	_set_train_at(session, path, steep_s, 0.0, front_offset)
	session.refresh_view()
	var steep_tf: Transform3D = rig.vehicle_transform(0)
	var steep_pitch: float = _pitch_deg(steep_tf)
	var steep_exp: float = _rail_pitch_deg(world, path, sim.car_s(0), float(rig._bogie_half[0]))
	var steep_yf: float = float(world.rail_level(clampf(sim.car_s(0) + float(rig._bogie_half[0]), 0.0, path.length)))
	var steep_yr: float = float(world.rail_level(clampf(sim.car_s(0) - float(rig._bogie_half[0]), 0.0, path.length)))
	print("[PITCH_PROOF] steepest: car0_s=%.2f pitch_deg=%.4f expected_deg=%.4f err_deg=%.4f front_bogie_y=%.3f rear_bogie_y=%.3f rise_m=%.3f" % [sim.car_s(0), steep_pitch, steep_exp, steep_pitch - steep_exp, steep_yf, steep_yr, steep_yf - steep_yr])
	# 2. Pitch change between the first and last vehicle, placed where the
	# rail pitch changes most under the consist.
	var ncar: int = sim.car_count()
	var offsets: Array = []
	for i in range(ncar):
		offsets.append(sim.car_s(i) - sim.car_s(0))
	var pair_best := 0.0
	var pair_lead := steep_s
	var pair_lo: int = maxi(120, int(steep_s) - 800)
	var pair_hi: int = mini(int(path.length - sim.consist_length() - 60.0), int(steep_s) + 800)
	for cand_s in range(pair_lo, pair_hi, 5):
		var p0: float = path.bogie_tilt(float(cand_s), float(rig._bogie_half[0]))
		var pl: float = path.bogie_tilt(float(cand_s) + float(offsets[ncar - 1]), float(rig._bogie_half[ncar - 1]))
		if absf(pl - p0) > pair_best:
			pair_best = absf(pl - p0)
			pair_lead = float(cand_s)
	_set_train_at(session, path, pair_lead, 0.0, front_offset)
	session.refresh_view()
	var pair_p0: float = _pitch_deg(rig.vehicle_transform(0))
	var pair_pl: float = _pitch_deg(rig.vehicle_transform(ncar - 1))
	var pair_e0: float = _rail_pitch_deg(world, path, sim.car_s(0), float(rig._bogie_half[0]))
	var pair_el: float = _rail_pitch_deg(world, path, sim.car_s(ncar - 1), float(rig._bogie_half[ncar - 1]))
	print("[PITCH_PROOF] pair: lead_s=%.1f car0_s=%.2f pitch0_deg=%.4f car%d_s=%.2f pitchN_deg=%.4f diff_deg=%.4f expected_diff_deg=%.4f err_deg=%.4f" % [pair_lead, sim.car_s(0), pair_p0, ncar - 1, sim.car_s(ncar - 1), pair_pl, pair_pl - pair_p0, pair_el - pair_e0, (pair_pl - pair_p0) - (pair_el - pair_e0)])
	# 3. Whole route scan for the worst body pitch and vertical step jump
	# (this catches a kink at a joint or switch).
	var sc_max_pitch := 0.0
	var sc_max_pitch_s := 0.0
	var sc_max_step := 0.0
	var sc_max_step_s := 0.0
	var sc_max_jump := 0.0
	var sc_max_jump_s := 0.0
	var sc_max_pitch_jump := 0.0
	var sc_max_pitch_jump_s := 0.0
	var prev_y := 0.0
	var prev_pitch := 0.0
	var prev_s := 0.0
	var prev_step := 0.0
	var prev_pstep := 0.0
	var sc_s := 15.0
	while sc_s <= path.length - 15.0:
		var tf: Transform3D = path.transform_vehicle(sc_s, half_max)
		var pdeg: float = _pitch_deg(tf)
		var oy: float = tf.origin.y
		if absf(pdeg) > sc_max_pitch:
			sc_max_pitch = absf(pdeg)
			sc_max_pitch_s = sc_s
		if prev_s > 0.0:
			var d: float = sc_s - prev_s
			var st: float = absf(oy - prev_y) / d
			var pst: float = absf(pdeg - prev_pitch) / d
			if st > sc_max_step:
				sc_max_step = st
				sc_max_step_s = sc_s
			if prev_step > 0.0:
				var jp: float = absf(st - prev_step)
				if jp > sc_max_jump:
					sc_max_jump = jp
					sc_max_jump_s = sc_s
				var pjp: float = absf(pst - prev_pstep)
				if pjp > sc_max_pitch_jump:
					sc_max_pitch_jump = pjp
					sc_max_pitch_jump_s = sc_s
			prev_step = st
			prev_pstep = pst
		prev_y = oy
		prev_pitch = pdeg
		prev_s = sc_s
		sc_s += 0.5
	print("[PITCH_PROOF] scan: half_m=%.2f max_pitch_deg=%.4f at_s=%.1f max_body_step=%.5f at_s=%.1f max_step_jump=%.5f at_s=%.1f max_pitch_step_jump=%.5f at_s=%.1f" % [half_max, sc_max_pitch, sc_max_pitch_s, sc_max_step, sc_max_step_s, sc_max_jump, sc_max_jump_s, sc_max_pitch_jump, sc_max_pitch_jump_s])
	# 4. Camera vertical step per metre and pitch steps over the steepest
	# section and across the profile joint, in chase and cab views.
	for mode in ["chase", "cab"]:
		var steep_res: Dictionary = _run_motion_probe(session, path, world, mode, steep_s - 90.0, 20.0, 480, steep_s, 50.0, front_offset)
		print("[PITCH_PROOF] motion steep %s: frames=%d cam_step_max=%.5f cam_step_mean=%.5f grade_mean=%.5f cam_dev_max=%.5f cam_step_jump=%.5f body_step_max=%.5f body_dev_max=%.5f pitch_max_deg=%.4f pitch_step_jump=%.5f" % [
			mode, int(steep_res["n"]), float(steep_res["cam_step_max"]), float(steep_res["cam_step_mean"]), float(steep_res["grade_mean"]), float(steep_res["cam_dev_max"]), float(steep_res["cam_jump_max"]), float(steep_res["body_step_max"]), float(steep_res["body_dev_max"]), float(steep_res["pitch_deg_max"]), float(steep_res["pitch_step_jump_max"])])
		var joint_res: Dictionary = _run_motion_probe(session, path, world, mode, joint_s - 45.0, 20.0, 240, joint_s, 15.0, front_offset)
		print("[PITCH_PROOF] motion joint %s: frames=%d cam_step_max=%.5f cam_step_mean=%.5f grade_mean=%.5f cam_dev_max=%.5f cam_step_jump=%.5f body_step_max=%.5f body_dev_max=%.5f pitch_max_deg=%.4f pitch_step_jump=%.5f" % [
			mode, int(joint_res["n"]), float(joint_res["cam_step_max"]), float(joint_res["cam_step_mean"]), float(joint_res["grade_mean"]), float(joint_res["cam_dev_max"]), float(joint_res["cam_jump_max"]), float(joint_res["body_step_max"]), float(joint_res["body_dev_max"]), float(joint_res["pitch_deg_max"]), float(joint_res["pitch_step_jump_max"])])
	# 5. Same-position frames: steepest section and profile joint, cab + chase.
	# Optional overrides pin the frame locations so before and after frames are
	# taken from the same camera positions even when the worst kink moves.
	var frame_steep: float = steep_s
	var frame_joint: float = joint_s
	if OS.get_environment("OW_PROOF_FRAME_STEEP_S") != "":
		frame_steep = float(OS.get_environment("OW_PROOF_FRAME_STEEP_S"))
	if OS.get_environment("OW_PROOF_FRAME_JOINT_S") != "":
		frame_joint = float(OS.get_environment("OW_PROOF_FRAME_JOINT_S"))
	await _frame_view(host, session, path, frame_steep, front_offset, "chase", "steep", "06_steep_chase.png")
	await _frame_view(host, session, path, frame_steep, front_offset, "cab", "steep", "07_steep_cab.png")
	await _frame_view(host, session, path, frame_joint, front_offset, "chase", "joint", "08_joint_chase.png")
	await _frame_view(host, session, path, frame_joint, front_offset, "cab", "joint", "09_joint_cab.png")


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	no_shots = OS.get_environment("OW_DRIVE_NO_SHOTS").strip_edges() != ""
	frames_only = OS.get_environment("OW_PROOF_FRAMES_ONLY").strip_edges() != ""
	zip = OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var store = host.store
	if store != null:
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = 12.0
		store.settings["time_of_day"] = 12.0
		store.settings["ow_weather_mode"] = "Preset"
		store.settings["ow_weather_preset"] = "clear"
		store.settings["weather"] = "Clear"
		host._on_options_changed()
		if host.conditions != null:
			host.conditions.sync_weather(0.0)
			host.conditions._blend = 1.0
			if not host.conditions._to.is_empty():
				host.conditions.shown = host.conditions._to.duplicate(true)
				host.conditions.weather_state = host.conditions.shown
	var menu = host.menu
	var m = host.map_screen
	if menu == null or store == null or m == null:
		_fail("menu, store or map screen missing")
		host.get_tree().quit(1)
		return
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[DRIVE_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	# Plan Stirling - Dunblane on NWR only from the map screen.
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if menu != null:
		menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(6)
	store.settings["map_source"] = "NWR only"
	store.settings["nwr_zip"] = zip
	m._plan = {}
	m._plan_pending = false
	m._preview_state = ""
	m._preview_error = ""
	m._start = P_START.duplicate(true)
	m._end = P_END.duplicate(true)
	m._start_preview()
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < 150000:
		await host.get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			break
	m.queue_redraw()
	await host._frames(8)
	var plan: Dictionary = m._plan
	print("[DRIVE_PROOF] plan: state=%s source=%s len=%.0f m links=%d points=%d can_drive=%s snap=%.0f/%.0f" % [
		str(m._preview_state), str(plan.get("source", "")), float(plan.get("length_m", 0.0)), int(plan.get("links_used", 0)),
		int(plan.get("points", PackedFloat64Array()).size() / 2), str(plan.get("can_drive", false)),
		float(plan.get("start_snap_m", 0.0)), float(plan.get("end_snap_m", 0.0))])
	if m._preview_state != "ready" or plan.is_empty():
		_fail("no map plan (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		host.get_tree().quit(1)
		return
	# Plan polyline diagnostics: worst turn at a measured point.
	var plan_pts: PackedFloat64Array = plan["points"]
	var plan_n := int(plan_pts.size() / 2)
	var plan_worst := 0.0
	var plan_wi := -1
	for i in range(1, plan_n - 1):
		var ax := plan_pts[(i - 1) * 2] - plan_pts[i * 2]
		var ay := plan_pts[(i - 1) * 2 + 1] - plan_pts[i * 2 + 1]
		var bx := plan_pts[(i + 1) * 2] - plan_pts[i * 2]
		var by := plan_pts[(i + 1) * 2 + 1] - plan_pts[i * 2 + 1]
		var la := sqrt(ax * ax + ay * ay)
		var lb := sqrt(bx * bx + by * by)
		if la < 1e-9 or lb < 1e-9:
			continue
		var a := 180.0 - rad_to_deg(acos(clampf((ax * bx + ay * by) / (la * lb), -1.0, 1.0)))
		if a > plan_worst:
			plan_worst = a
			plan_wi = i
	print("[DRIVE_PROOF] plan turn: worst=%.2f deg at point %d/%d (%.6f,%.6f)" % [plan_worst, plan_wi, plan_n, plan_pts[plan_wi * 2] if plan_wi >= 0 else 0.0, plan_pts[plan_wi * 2 + 1] if plan_wi >= 0 else 0.0])
	var pdump := OS.get_environment("OW_PLAN_DUMP").strip_edges()
	if pdump != "":
		var pf := FileAccess.open(pdump, FileAccess.WRITE)
		if pf != null:
			for i in range(plan_n):
				pf.store_line("%.7f,%.7f" % [plan_pts[i * 2], plan_pts[i * 2 + 1]])
			pf.close()
	var top: Array = []
	for i in range(1, plan_n - 1):
		var ax2 := plan_pts[(i - 1) * 2] - plan_pts[i * 2]
		var ay2 := plan_pts[(i - 1) * 2 + 1] - plan_pts[i * 2 + 1]
		var bx2 := plan_pts[(i + 1) * 2] - plan_pts[i * 2]
		var by2 := plan_pts[(i + 1) * 2 + 1] - plan_pts[i * 2 + 1]
		var la2 := sqrt(ax2 * ax2 + ay2 * ay2)
		var lb2 := sqrt(bx2 * bx2 + by2 * by2)
		if la2 < 1e-9 or lb2 < 1e-9:
			continue
		var a2 := 180.0 - rad_to_deg(acos(clampf((ax2 * bx2 + ay2 * by2) / (la2 * lb2), -1.0, 1.0)))
		top.append([a2, i, la2 * 111000.0, lb2 * 111000.0])
	top.sort_custom(func(x, y): return float(x[0]) > float(y[0]))
	var ts := ""
	for k in range(mini(10, top.size())):
		ts += " [%d %.1f deg %.0f/%.0f m]" % [int(top[k][1]), float(top[k][0]), float(top[k][2]), float(top[k][3])]
	print("[DRIVE_PROOF] plan top turns:%s" % ts)
	await _shot(host, "01_map_plan.png")
	var point: Dictionary = m._make_drive_point()
	# Mimic the real map screen: the search box has keyboard focus when the
	# player clicks START DRIVING with the mouse.
	if m._search_edit != null:
		m._search_edit.grab_focus()
		print("[DRIVE_PROOF] focus before start: %s" % str(host.get_viewport().gui_get_focus_owner()))
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	var world = host.world
	var session = host.session
	var path = host.path
	var sim = session.sim
	session.set_process(false)
	if frames_only:
		await _pitch_vibration_proof(host, world, session, path)
		print("[DRIVE_PROOF] RESULT %s frames=%d frames_only" % ["FAIL" if failed else "PASS", shots])
		host.get_tree().quit(1 if failed else 0)
		return
	var sf0: float = sim.get_s_front()
	print("[DRIVE_PROOF] start: train=%s path_len=%.1f s_front=%.2f world_route_first_s=%.2f car_count=%d consist=%.1f throttle=%d brake=%d reverser=%d speed=%.3f kmh pipe=%.1f cyl=%.1f enforce=%s" % [
		str(session.info.get("name", "")), path.length, sf0, float(world.route_first_s()), sim.car_count(), sim.consist_length(),
		sim.get_throttle(), sim.get_brake(), sim.get_reverser(), float(sim.speed_kmh()), sim.brake_pipe_psi(), sim.brake_cyl_psi(), str(sim.get_enforce_speed_limit())])
	print("[DRIVE_PROOF] start path samples: s=0 pos=%s | s=%.0f pos=%s grade=%.2f%%" % [
		str(path.sample(0.0)["pos"]), sf0, str(path.sample(sf0)["pos"]), float(path.sample(sf0)["grade"])])
	var cp: Dictionary = world.curve_proof(float(world.route_first_s()), float(world.route_last_s()))
	print("[DRIVE_PROOF] curve route: before=%.2f deg after=%.2f deg plan_before=%.2f deg route_dev=%.3f m gap=%.3f m" % [
		float(cp.get("max_angle_before", 0.0)), float(cp.get("max_angle_after", 0.0)), float(cp.get("nwr_plan_angle_before", 0.0)),
		float(cp.get("nwr_route_dev_after", 0.0)), float(cp.get("max_route_track_gap", 0.0))])
	print("[DRIVE_PROOF] curve nwr tracks: before=%.2f deg after=%.2f deg joint_before=%.2f joint_after=%.2f dev_before=0.000 dev_after=%.3f m points=%d joints=%d->%d connectors=%d connector_angle=%.2f deg" % [
		float(cp.get("nwr_track_angle_before", 0.0)), float(cp.get("nwr_track_angle_after", 0.0)),
		float(cp.get("nwr_joint_angle_before", 0.0)), float(cp.get("nwr_joint_angle_after", 0.0)),
		float(cp.get("nwr_track_dev_after", 0.0)), int(cp.get("nwr_measured_points", 0)),
		int(cp.get("nwr_track_joints_before", 0)), int(cp.get("nwr_track_joints_after", 0)),
		int(cp.get("nwr_connectors", 0)), float(cp.get("nwr_connector_angle_after", 0.0))])
	# Diagnostic: real-time _process path (headless or rendered).
	if OS.get_environment("OW_DRIVE_REALTIME") != "":
		session.set_process(true)
		for i in range(8):
			sim.notch_up()
		var t0r := Time.get_ticks_msec()
		var nextp := t0r
		while Time.get_ticks_msec() - t0r < 4000:
			await host.get_tree().process_frame
			if Time.get_ticks_msec() - nextp >= 1000:
				nextp = Time.get_ticks_msec()
				print("[DRIVE_PROOF] realtime t=%d ms s=%.2f v=%.3f kmh=%.2f mph=%.2f throttle=%d brake=%d process=%s frames=%d fps=%.0f" % [nextp - t0r, float(sim.get_s_front()), float(sim.get_speed_mps()), float(sim.speed_kmh()), float(sim.speed_mph()), sim.get_throttle(), sim.get_brake(), str(session.is_processing()), Engine.get_process_frames(), Engine.get_frames_per_second()])
		session.set_process(false)
		sim.set_speed_mps(0.0)
		sim.set_s_front(sf0)
		for i in range(8):
			sim.notch_up()
		sim.set_brake(0)
	# Full power from standstill, as a player holding the throttle open.
	if OS.get_environment("OW_DRIVE_KEYS") != "":
		var klog0: int = sim.get_throttle()
		for i in range(8):
			var ev := InputEventKey.new()
			ev.keycode = KEY_W
			ev.physical_keycode = KEY_W
			ev.pressed = true
			Input.parse_input_event(ev)
			await host.get_tree().process_frame
			var ev2 := InputEventKey.new()
			ev2.keycode = KEY_W
			ev2.physical_keycode = KEY_W
			ev2.pressed = false
			Input.parse_input_event(ev2)
			await host.get_tree().process_frame
		print("[DRIVE_PROOF] W key x8: throttle %d -> %d brake=%d focus_owner=%s" % [klog0, sim.get_throttle(), sim.get_brake(), str(host.get_viewport().gui_get_focus_owner())])
		if sim.get_throttle() != 8:
			_fail("W key did not raise throttle to 8 (throttle=%d)" % sim.get_throttle())
	else:
		for i in range(8):
			sim.notch_up()
	sim.set_brake(0)
	if sim.get_throttle() != 8 or sim.get_brake() != 0 or sim.get_reverser() != 0:
		_fail("full power setup failed: throttle=%d brake=%d reverser=%d" % [sim.get_throttle(), sim.get_brake(), sim.get_reverser()])
	var s_start: float = sim.get_s_front()
	for sec in range(1, 21):
		for k in range(20):
			session._step_sim(0.05)
		var tt: Dictionary = _totals(session)
		print("[DRIVE_PROOF] power t=%2d s=%.1f v=%.3f m/s (%.2f km/h, %.2f mph) thrust=%.1f kN resistance=%.1f kN brake=%.1f kN gravity=%.1f kN net=%.1f kN pipe=%.1f cyl=%.1f throttle=%d brake=%d coupler0=%.1f kN slack0=%.3f m" % [
			sec, float(sim.get_s_front()), float(sim.get_speed_mps()), float(sim.speed_kmh()), float(sim.speed_mph()),
			float(tt["thr"]), float(tt["res"]), float(tt["brk"]), float(tt["grav"]), float(tt["net"]),
			sim.brake_pipe_psi(), sim.brake_cyl_psi(), sim.get_throttle(), sim.get_brake(),
			float(sim.coupler_force_kn(0)) if sim.coupler_count() > 0 else 0.0,
			float(sim.coupler_slack_m(0)) if sim.coupler_count() > 0 else 0.0])
	var v20: float = sim.speed_kmh()
	var d20: float = sim.get_s_front() - s_start
	print("[DRIVE_PROOF] power summary: 20 s speed=%.2f km/h, moved %.1f m, rss=%.0f MB" % [v20, d20, _rss_mb()])
	if v20 < 5.0 or d20 < 5.0:
		_fail("train did not move at full power from standstill: speed=%.2f km/h moved=%.1f m" % [v20, d20])
	# Frame while moving at speed.
	session.refresh_view()
	await host._frames(6)
	session._place()
	await _shot(host, "02_moving_from_standstill.png")
	# Brake to a stop.
	session.set_process(false)
	sim.set_throttle(0)
	for i in range(5):
		sim.brake_apply()
	var s_brake0: float = sim.get_s_front()
	var t_stop := 0
	for sec in range(1, 121):
		for k in range(20):
			session._step_sim(0.05)
		t_stop = sec
		var tt2: Dictionary = _totals(session)
		if sec <= 8 or sec % 5 == 0 or sim.speed_kmh() < 0.2:
			print("[DRIVE_PROOF] brake t=%2d s=%.1f v=%.3f m/s (%.2f km/h) brake=%.1f kN cylinder=%.1f psi net=%.1f kN throttle=%d brake=%d" % [
				sec, float(sim.get_s_front()), float(sim.get_speed_mps()), float(sim.speed_kmh()), float(tt2["brk"]),
				sim.brake_cyl_psi(), float(tt2["net"]), sim.get_throttle(), sim.get_brake()])
		if float(sim.speed_kmh()) < 0.05 and float(sim.get_speed_mps()) == 0.0:
			break
	var stop_kmh: float = sim.speed_kmh()
	var stop_dist: float = sim.get_s_front() - s_brake0
	print("[DRIVE_PROOF] brake summary: stopped in %d s over %.1f m; speed=%.3f km/h s=%.1f brake=%d throttle=%d" % [t_stop, stop_dist, stop_kmh, float(sim.get_s_front()), sim.get_brake(), sim.get_throttle()])
	if stop_kmh > 0.05:
		_fail("train did not stop under full brake: speed=%.2f km/h after %d s" % [stop_kmh, t_stop])
	session.refresh_view()
	await host._frames(6)
	await _shot(host, "03_stopped_after_brake.png")
	await _pitch_vibration_proof(host, world, session, path)
	# Same-bend geometry frames (before/after comparison): top-down and a low
	# view along the rails, with the train and HUD hidden so the centreline is
	# clear. Camera is fixed by s and lateral offset only.
	var btag := OS.get_environment("OW_BEND_TAG").strip_edges()
	if btag != "" and not no_shots:
		var bend_s := float(OS.get_environment("OW_BEND_S").strip_edges()) if OS.get_environment("OW_BEND_S").strip_edges() != "" else float(cp.get("tight_s", 0.0))
		bend_s = clampf(bend_s, 40.0, path.length - 40.0)
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		session.sim.set_s_front(clampf(bend_s, sim.consist_length() + 5.0, path.length - 5.0))
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
		await host._frames(8)
		var bp: Vector3 = world.rail_point(bend_s, 0.0, 0.0)
		var beye := Vector3(bp.x, bp.y + 34.0, bp.z + 0.05)
		host._cam(beye, Vector3(bp.x, bp.y, bp.z), 50.0, Vector3(0.0, 0.0, -1.0))
		await host._frames(6)
		host._cam(beye, Vector3(bp.x, bp.y, bp.z), 50.0, Vector3(0.0, 0.0, -1.0))
		await _shot(host, "04_bend_%s_top.png" % btag)
		var bp2: Vector3 = world.rail_point(bend_s - 55.0, 0.0, 0.0)
		host._cam(Vector3(bp2.x, bp2.y + 15.0, bp2.z), Vector3(bp.x, bp.y + 0.3, bp.z), 55.0)
		await host._frames(6)
		host._cam(Vector3(bp2.x, bp2.y + 15.0, bp2.z), Vector3(bp.x, bp.y + 0.3, bp.z), 55.0)
		await _shot(host, "05_bend_%s_rails.png" % btag)
		print("[DRIVE_PROOF] bend frames at s=%.1f point=(%.1f,%.1f,%.1f)" % [bend_s, bp.x, bp.y, bp.z])
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[DRIVE_PROOF] RESULT PASS frames=%d rss_end=%.0f MB" % [shots, _rss_mb()])
		host.get_tree().quit(0)
	else:
		print("[DRIVE_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
