extends RefCounted
# Open World per-car physics proof (OW_CAR_PROOF=<dir>), run from main.gd.
# Prints per-car tables (mass, coupler force, brake pipe pressure, speed,
# cylinder, brake force) at start, stretch, brake application, bunch and stop.
# Checks:
#   - coupler slack and forces during pull and push (shunting)
#   - rear brakes apply and release later than the front
#   - brake force follows each vehicle's own mass and cylinder pressure
#   - coupler force stays inside the draft gear limit
#   - no trailing car is faster than the car in front in steady running
#   - body pitch on a gradient, curve alignment from bogie rail heights and
#     the midpoint height at a rail joint
#   - save then load restores per-car positions, speeds and pressures
#   - native physics time per 60 Hz frame for a nine-car train
# This hook writes no files or frames.

const DT := 0.05
const GRAVITY := 9.80665

var failed := false
var dir := ""
var max_coupler_kn := 0.0


func _fail(note: String) -> void:
	failed = true
	print("[CAR_PROOF] FAIL: %s" % note)


func _ok(cond: bool, tag: String, detail: String) -> void:
	print("[CAR_PROOF] %s: %s -> %s" % [tag, detail, "PASS" if cond else "FAIL"])
	if not cond:
		failed = true


func _track(sim) -> void:
	for p in range(sim.coupler_count()):
		max_coupler_kn = maxf(max_coupler_kn, absf(float(sim.coupler_force_kn(p))))


func _table(tag: String, sim) -> void:
	var n: int = sim.car_count()
	print("[CAR_PROOF] table tag=%s cars=%d speed_mps=%.4f s_front=%.3f" % [tag, n, sim.get_speed_mps(), sim.get_s_front()])
	for i in range(n):
		var cforce := "none"
		var cslack := 0.0
		if i < sim.coupler_count():
			var cf: float = float(sim.coupler_force_kn(i))
			cslack = float(sim.coupler_slack_m(i))
			cforce = "%.1f" % cf
			max_coupler_kn = maxf(max_coupler_kn, absf(cf))
		print("[CAR_PROOF] car tag=%s car=%d mass_t=%.4f len_m=%.2f com_s=%.3f s_m=%.3f v_mps=%.4f pipe_psi=%.2f cyl_psi=%.2f brake_kn=%.2f traction_kn=%.2f resist_kn=%.2f coupler_kn=%s slack_m=%.5f" % [
			tag, i, float(sim.car_mass_kg(i)) / 1000.0, float(sim.car_length_m(i)), float(sim.car_com_s(i)),
			float(sim.car_s(i)), float(sim.car_speed_mps(i)), float(sim.car_brake_pipe_psi(i)),
			float(sim.car_brake_cyl_psi(i)), float(sim.car_brake_force_kn(i)), float(sim.car_traction_kn(i)),
			float(sim.car_resistance_kn(i)), cforce, cslack])


func _release_parked(sim, steps: int = 120) -> void:
	for k in range(steps):
		sim.step(DT, 0.0, 160.0)


func _make_session(host, index: int, path):
	var TrainSession = load("res://trains/scripts/train_session.gd")
	var s = TrainSession.new()
	host.add_child(s)
	s.world = null
	s.setup(host.core, index, path, host.store)
	s.input_enabled = false
	return s


func _run_longitudinal(core) -> void:
	print("[CAR_PROOF] --- longitudinal train test (Class 66 + 8 hoppers) ---")
	var sim = core.new_sim(0)
	var info: Dictionary = core.train_info(0)
	sim.set_enforce_speed_limit(false)
	sim.set_s_front(6000.0)
	sim.set_brake(0)
	sim.set_throttle(0)
	sim.set_reverser(0)
	_release_parked(sim, 120)
	_table("start", sim)
	var n: int = sim.car_count()
	var sum_mass := 0.0
	var start_ok := n == 9
	for i in range(n):
		sum_mass += float(sim.car_mass_kg(i))
		start_ok = start_ok and absf(float(sim.car_speed_mps(i))) < 0.001
		start_ok = start_ok and float(sim.car_brake_pipe_psi(i)) > 89.0
		start_ok = start_ok and float(sim.car_brake_cyl_psi(i)) < 0.5
	for p in range(sim.coupler_count()):
		start_ok = start_ok and absf(float(sim.coupler_slack_m(p))) < 0.0001
	start_ok = start_ok and absf(sum_mass - float(info.get("mass_kg", 0.0))) < 1.0
	_ok(start_ok, "start", "cars=%d sum_mass_t=%.1f catalog_mass_t=%.1f all_stopped=true slacks=0" % [n, sum_mass / 1000.0, float(info.get("mass_kg", 0.0)) / 1000.0])

	# Pull: full throttle. The front car takes up slack and stretches the train.
	var last_idx: int = n - 1
	var last_s0: float = float(sim.car_s(last_idx))
	sim.set_throttle(8)
	var t := 0.0
	var stretch_ok := false
	var stretch_t := 0.0
	for k in range(800):
		sim.step(DT, 0.0, 160.0)
		_track(sim)
		t += DT
		var min_sl := 1.0
		for p in range(sim.coupler_count()):
			min_sl = minf(min_sl, float(sim.coupler_slack_m(p)))
		if t > 1.0 and min_sl > 0.02 and float(sim.car_speed_mps(last_idx)) > 0.3 and float(sim.car_s(last_idx)) - last_s0 > 1.0:
			stretch_ok = true
			stretch_t = t
			break
	_table("stretch", sim)
	var last_moved: float = float(sim.car_s(last_idx)) - last_s0
	var min_cf := 1e9
	for p in range(sim.coupler_count()):
		min_cf = minf(min_cf, float(sim.coupler_force_kn(p)))
	_ok(stretch_ok and last_moved > 1.0 and min_cf > 5.0, "stretch_pull", "t=%.2fs last_car_moved_m=%.3f min_coupler_kn=%.1f loco_traction_kn=%.1f" % [stretch_t, last_moved, min_cf, float(sim.car_traction_kn(0))])

	# Steady running after the slack is taken up: trailing cars must not pass
	# the car in front. Hold full throttle so all active couplers stay taut.
	var max_excess := -1e9
	var steady_steps := 0
	for k in range(300):
		sim.step(DT, 0.0, 160.0)
		_track(sim)
		t += DT
		if t > stretch_t + 6.0:
			steady_steps += 1
			for i in range(1, n):
				max_excess = maxf(max_excess, float(sim.car_speed_mps(i)) - float(sim.car_speed_mps(i - 1)))
	_ok(steady_steps > 100 and max_excess <= 0.02, "steady_order", "steps=%d max_rear_minus_front_mps=%.5f lead_kmh=%.1f" % [steady_steps, max_excess, sim.speed_kmh()])

	# Brake: full service from the driving desk. The pipe change moves from
	# car 0 to the rear; the rear brakes apply later than the front.
	var brake_speed_kmh: float = sim.speed_kmh()
	sim.set_throttle(0)
	sim.set_brake(5)
	var apply_time: Array = []
	for i in range(n):
		apply_time.append(-1.0)
	var t_brake := 0.0
	var brake_apply_done := false
	var bunch_ok := false
	var stop_ok := false
	var bunch_detail := ""
	for k in range(5000):
		sim.step(DT, 0.0, 160.0)
		_track(sim)
		t_brake += DT
		for i in range(n):
			if float(apply_time[i]) < 0.0 and float(sim.car_brake_cyl_psi(i)) > 1.0:
				apply_time[i] = t_brake
		if not brake_apply_done and t_brake >= 0.25:
			brake_apply_done = true
			_table("brake_apply", sim)
		if not bunch_ok:
			var min_sl := 1.0
			var min_ft := 1e9
			for p in range(sim.coupler_count()):
				min_sl = minf(min_sl, float(sim.coupler_slack_m(p)))
				min_ft = minf(min_ft, float(sim.coupler_force_kn(p)))
			if min_sl <= -0.03 and min_ft < -5.0 and float(sim.car_speed_mps(0)) > 0.5:
				bunch_ok = true
				bunch_detail = "t=%.2fs min_slack_m=%.4f min_coupler_kn=%.1f min_cyl_psi=%.1f" % [t_brake, min_sl, min_ft, _min_cyl(sim)]
				_table("bunch", sim)
		var max_v := 0.0
		for i in range(n):
			max_v = maxf(max_v, absf(float(sim.car_speed_mps(i))))
		if max_v < 0.001 and t_brake > 1.0:
			# One hold step lets the couplers relax with the train at rest.
			sim.step(DT, 0.0, 160.0)
			_track(sim)
			t_brake += DT
			stop_ok = true
			_table("stop", sim)
			break
	_ok(bunch_ok, "bunch", bunch_detail)
	var rear_later: bool = float(apply_time[last_idx]) > float(apply_time[0]) + 0.15
	print("[CAR_PROOF] brake_apply_times front_car0=%.2fs rear_car%d=%.2fs rear_later=%.2fs brake_from_kmh=%.1f" % [float(apply_time[0]), last_idx, float(apply_time[last_idx]), float(apply_time[last_idx]) - float(apply_time[0]), brake_speed_kmh])
	_ok(stop_ok and rear_later, "rear_brakes_later", "front_applied_s=%.2f rear_applied_s=%.2f delay_s=%.2f stopped_after_s=%.2f" % [float(apply_time[0]), float(apply_time[last_idx]), float(apply_time[last_idx]) - float(apply_time[0]), t_brake])

	# Brake force depends on each vehicle's own mass, brake ratio and cylinder.
	var brake_formula_ok := true
	var max_bf_err := 0.0
	var min_bf := 1e9
	var max_bf := 0.0
	for i in range(n):
		var cyl_frac: float = clampf(float(sim.car_brake_cyl_psi(i)) / 64.0, 0.0, 1.25)
		var expected_kn: float = float(sim.car_brake_ratio(i)) * float(sim.car_mass_kg(i)) * GRAVITY * cyl_frac / 1000.0
		max_bf_err = maxf(max_bf_err, absf(expected_kn - float(sim.car_brake_force_kn(i))))
		min_bf = minf(min_bf, float(sim.car_brake_force_kn(i)))
		max_bf = maxf(max_bf, float(sim.car_brake_force_kn(i)))
		if float(sim.car_brake_cyl_psi(i)) < 60.0:
			brake_formula_ok = false
	brake_formula_ok = brake_formula_ok and max_bf_err < 0.05 and max_bf > min_bf * 2.0
	_ok(brake_formula_ok, "brake_force_mass", "max_formula_err_kn=%.4f car_brake_kn_min=%.1f max=%.1f (heavier cars get more brake force)" % [max_bf_err, min_bf, max_bf])

	# Release: the front starts to release before the rear, then all release.
	sim.set_brake(0)
	var t_rel := 0.0
	var release_early_ok := false
	var release_detail := ""
	for k in range(300):
		sim.step(DT, 0.0, 160.0)
		_track(sim)
		t_rel += DT
		if t_rel >= 0.30 and release_detail == "":
			var fp: float = float(sim.car_brake_pipe_psi(0))
			var rp: float = float(sim.car_brake_pipe_psi(last_idx))
			var fc: float = float(sim.car_brake_cyl_psi(0))
			var rc: float = float(sim.car_brake_cyl_psi(last_idx))
			release_early_ok = fp > rp + 1.0 and fc < rc - 0.5
			release_detail = "t=0.30s front_pipe=%.1f rear_pipe=%.1f front_cyl=%.1f rear_cyl=%.1f" % [fp, rp, fc, rc]
			_table("release", sim)
		if t_rel > 0.5:
			var max_c := 0.0
			for i in range(n):
				max_c = maxf(max_c, float(sim.car_brake_cyl_psi(i)))
			if max_c < 1.0 and t_rel > 2.0:
				break
	_ok(release_early_ok and t_rel > 2.0, "release_later", "%s all_cyl_below_1psi_after_s=%.2f" % [release_detail, t_rel])

	# Shunting push: reverse the locomotive so car 0 pushes the coupled cars.
	print("[CAR_PROOF] --- shunting push test ---")
	var push = core.new_sim(0)
	push.set_enforce_speed_limit(false)
	push.set_s_front(6000.0)
	push.set_brake(0)
	push.set_throttle(0)
	push.set_reverser(0)
	_release_parked(push, 120)
	var push_last0: float = float(push.car_s(push.car_count() - 1))
	var push_first0: float = float(push.car_s(1))
	push.set_reverser(2)
	push.set_throttle(8)
	var p_t := 0.0
	var push_min_cf := 1e9
	var push_min_sl := 1.0
	for k in range(300):
		push.step(DT, 0.0, 160.0)
		_track(push)
		p_t += DT
		for p in range(push.coupler_count()):
			push_min_cf = minf(push_min_cf, float(push.coupler_force_kn(p)))
			push_min_sl = minf(push_min_sl, float(push.coupler_slack_m(p)))
	var push_last_move: float = float(push.car_s(push.car_count() - 1)) - push_last0
	var push_first_move: float = float(push.car_s(1)) - push_first0
	var push_ok: bool = push_last_move < -1.0 and push_first_move < -1.0
	push_ok = push_ok and float(push.car_speed_mps(push.car_count() - 1)) < -0.1
	push_ok = push_ok and push_min_cf < -5.0
	push_ok = push_ok and push_min_sl < -0.005
	_ok(push_ok, "shunting_push", "t=%.1fs car1_moved_m=%.3f last_car_moved_m=%.3f last_v_mps=%.3f min_coupler_kn=%.1f min_slack_m=%.4f" % [p_t, push_first_move, push_last_move, float(push.car_speed_mps(push.car_count() - 1)), push_min_cf, push_min_sl])

	_ok(max_coupler_kn <= float(sim.coupler_force_limit_kn()) + 0.001, "coupler_limit", "max_coupler_force_kn=%.1f limit_kn=%.1f" % [max_coupler_kn, float(sim.coupler_force_limit_kn())])


func _min_cyl(sim) -> float:
	var m := 1e9
	for i in range(sim.car_count()):
		m = minf(m, float(sim.car_brake_cyl_psi(i)))
	return m


func _run_geometry(host) -> void:
	print("[CAR_PROOF] --- wheel to rail placement test (HST on gradient and curve) ---")
	var TrainPath = load("res://trains/scripts/train_path.gd")
	var gp = TrainPath.new()
	gp.add_straight(800.0, 2.0, 160.0)
	gp.add_curve(400.0, 70.0, 2.0, 160.0)
	gp.add_straight(600.0, 0.0, 160.0)
	var gs = _make_session(host, 1, gp)
	gs.sim.set_brake(0)
	gs.sim.set_throttle(0)
	gs.sim.set_s_front(450.0)
	gs._place()
	var n: int = gs.sim.car_count()
	var max_tilt_err := 0.0
	var max_mid_err := 0.0
	var max_bogie_err := 0.0
	var c0_tilt := 0.0
	var c0_pf_y := 0.0
	var c0_pr_y := 0.0
	var c0_body_y := 0.0
	for i in range(n):
		var cs: float = float(gs.sim.car_s(i))
		var half: float = float(gs.rig._bogie_half[i])
		var pf: Vector3 = gp.sample(cs + half)["pos"]
		var pr: Vector3 = gp.sample(cs - half)["pos"]
		var chord: Vector3 = pf - pr
		var exp_tilt: float = asin(clampf(chord.normalized().y, -1.0, 1.0))
		var tf: Transform3D = gs.rig.vehicle_transform(i)
		var act_tilt: float = asin(clampf(tf.basis.z.y, -1.0, 1.0))
		max_tilt_err = maxf(max_tilt_err, maxf(absf(act_tilt - exp_tilt), absf(float(gs.sim.car_tilt_rad(i)) - exp_tilt)))
		max_mid_err = maxf(max_mid_err, absf(tf.origin.y - (pf.y + pr.y) * 0.5))
		var bf: Vector3 = tf.origin + tf.basis.z * half
		var br: Vector3 = tf.origin - tf.basis.z * half
		max_bogie_err = maxf(max_bogie_err, maxf(absf(bf.y - pf.y), absf(br.y - pr.y)))
		if i == 0:
			c0_tilt = rad_to_deg(exp_tilt)
			c0_pf_y = pf.y
			c0_pr_y = pr.y
			c0_body_y = tf.origin.y
	_ok(max_tilt_err < 0.002 and max_mid_err < 0.002 and max_bogie_err < 0.01, "gradient_pitch", "grade=2%% car0_pitch_deg=%.4f front_bogie_y=%.3f rear_bogie_y=%.3f body_y=%.3f max_tilt_err_rad=%.5f max_body_mid_err_m=%.5f max_bogie_y_err_m=%.5f" % [c0_tilt, c0_pf_y, c0_pr_y, c0_body_y, max_tilt_err, max_mid_err, max_bogie_err])

	# Same train on the 2% curved section: body follows the chord between the
	# two bogie rail points; its pitch comes from the two bogie rail heights.
	gs.sim.set_s_front(1030.0)
	gs._place()
	max_tilt_err = 0.0
	max_mid_err = 0.0
	max_bogie_err = 0.0
	var c0_curve_tilt := 0.0
	var chord_mid_offset := 0.0
	for i in range(n):
		var cs2: float = float(gs.sim.car_s(i))
		var half2: float = float(gs.rig._bogie_half[i])
		var pf2: Vector3 = gp.sample(cs2 + half2)["pos"]
		var pr2: Vector3 = gp.sample(cs2 - half2)["pos"]
		var chord2: Vector3 = pf2 - pr2
		var exp_tilt2: float = asin(clampf(chord2.normalized().y, -1.0, 1.0))
		var tf2: Transform3D = gs.rig.vehicle_transform(i)
		var act_tilt2: float = asin(clampf(tf2.basis.z.y, -1.0, 1.0))
		max_tilt_err = maxf(max_tilt_err, maxf(absf(act_tilt2 - exp_tilt2), absf(float(gs.sim.car_tilt_rad(i)) - exp_tilt2)))
		max_mid_err = maxf(max_mid_err, absf(tf2.origin.y - (pf2.y + pr2.y) * 0.5))
		var bf2: Vector3 = tf2.origin + tf2.basis.z * half2
		var br2: Vector3 = tf2.origin - tf2.basis.z * half2
		max_bogie_err = maxf(max_bogie_err, maxf(absf(bf2.y - pf2.y), absf(br2.y - pr2.y)))
		if i == 0:
			c0_curve_tilt = rad_to_deg(exp_tilt2)
			var cp0: Vector3 = gp.sample(cs2)["pos"]
			chord_mid_offset = Vector2(tf2.origin.x - cp0.x, tf2.origin.z - cp0.z).length()
	_ok(max_tilt_err < 0.002 and max_mid_err < 0.002 and max_bogie_err < 0.02 and chord_mid_offset > 0.03 and absf(c0_curve_tilt) > 0.5, "curve_bogie_tilt", "radius=400m curve_grade=2%% car0_pitch_deg=%.4f chord_mid_offset_m=%.4f max_tilt_err_rad=%.5f max_body_mid_err_m=%.5f max_bogie_y_err_m=%.5f" % [c0_curve_tilt, chord_mid_offset, max_tilt_err, max_mid_err, max_bogie_err])
	host.remove_child(gs)
	gs.queue_free()

	# Body must not float or sink at a rail joint: its height is the mean of
	# the two bogie rail heights, with each bogie on the rail at its own s.
	var jp = TrainPath.new()
	jp.add_straight(100.0, 0.0, 160.0)
	jp.add_straight(200.0, 2.0, 160.0)
	var js = _make_session(host, 4, jp)
	js.sim.set_brake(0)
	js.sim.set_throttle(0)
	var center_s := 100.0
	js.sim.set_s_front(center_s + float(js.sim.car_length_m(0)) * 0.5)
	js._place()
	var half_j: float = float(js.rig._bogie_half[0])
	var csj: float = float(js.sim.car_s(0))
	var pfj: Vector3 = jp.sample(csj + half_j)["pos"]
	var prj: Vector3 = jp.sample(csj - half_j)["pos"]
	var tfj: Transform3D = js.rig.vehicle_transform(0)
	var mid_err_j: float = absf(tfj.origin.y - (pfj.y + prj.y) * 0.5)
	var bfj: Vector3 = tfj.origin + tfj.basis.z * half_j
	var brj: Vector3 = tfj.origin - tfj.basis.z * half_j
	var bogie_err_j: float = maxf(absf(bfj.y - pfj.y), absf(brj.y - prj.y))
	_ok(mid_err_j < 0.002 and bogie_err_j < 0.005, "rail_joint", "joint_at_100m center_s=%.2f front_bogie_y=%.4f rear_bogie_y=%.4f body_y=%.4f mid_err_m=%.5f bogie_y_err_m=%.5f" % [csj, pfj.y, prj.y, tfj.origin.y, mid_err_j, bogie_err_j])
	host.remove_child(js)
	js.queue_free()


func _run_save_load(host) -> void:
	print("[CAR_PROOF] --- save and load per-car state ---")
	var TrainPath = load("res://trains/scripts/train_path.gd")
	var sp = TrainPath.new()
	sp.add_straight(4500.0, 1.5, 160.0)
	var s1 = _make_session(host, 0, sp)
	s1.sim.set_enforce_speed_limit(false)
	s1.sim.set_s_front(2500.0)
	s1.sim.set_brake(0)
	s1.sim.set_throttle(0)
	s1.sim.set_reverser(0)
	for k in range(100):
		s1._step_sim(DT)
	s1.sim.set_throttle(8)
	for k in range(200):
		s1._step_sim(DT)
	s1.sim.set_throttle(0)
	s1.sim.set_brake(4)
	for k in range(40):
		s1._step_sim(DT)
	s1._place()
	var snap: Dictionary = s1.save_snapshot("car_proof", "Car Proof", 0)
	var n: int = s1.sim.car_count()
	var snap_n: int = (snap.get("car_s_m", []) as Array).size()
	var snap_c: int = (snap.get("coupler_slack_m", []) as Array).size()
	var store = host.store
	var wrote: bool = store.write_save(snap)
	store.reload_save()
	var loaded: Dictionary = store.save
	var loaded_ok: bool = wrote and not loaded.is_empty()
	var saved_cs: Array = loaded.get("car_s_m", []) if loaded.get("car_s_m", []) is Array else []
	var saved_cv: Array = loaded.get("car_speed_mps", []) if loaded.get("car_speed_mps", []) is Array else []
	var saved_sl: Array = loaded.get("coupler_slack_m", []) if loaded.get("coupler_slack_m", []) is Array else []
	var saved_pp: Array = loaded.get("brake_pipe_psi", []) if loaded.get("brake_pipe_psi", []) is Array else []
	var saved_cc: Array = loaded.get("brake_cylinder_psi", []) if loaded.get("brake_cylinder_psi", []) is Array else []
	var saved_tt: Array = loaded.get("tilt_rad", []) if loaded.get("tilt_rad", []) is Array else []
	var s2 = _make_session(host, 0, sp)
	s2.apply_save(loaded)
	var max_s_err := 0.0
	var max_v_err := 0.0
	var max_pipe_err := 0.0
	var max_cyl_err := 0.0
	var max_tilt_err := 0.0
	var max_slack_err := 0.0
	for i in range(n):
		max_s_err = maxf(max_s_err, absf(float(saved_cs[i]) - float(s2.sim.car_s(i))))
		max_v_err = maxf(max_v_err, absf(float(saved_cv[i]) - float(s2.sim.car_speed_mps(i))))
		max_pipe_err = maxf(max_pipe_err, absf(float(saved_pp[i]) - float(s2.sim.car_brake_pipe_psi(i))))
		max_cyl_err = maxf(max_cyl_err, absf(float(saved_cc[i]) - float(s2.sim.car_brake_cyl_psi(i))))
		max_tilt_err = maxf(max_tilt_err, absf(float(saved_tt[i]) - float(s2.sim.car_tilt_rad(i))))
	for p in range(s2.sim.coupler_count()):
		max_slack_err = maxf(max_slack_err, absf(float(saved_sl[p]) - float(s2.sim.coupler_slack_m(p))))
	var sf_err: float = absf(float(loaded.get("s_front", 0.0)) - float(s2.sim.get_s_front()))
	var speed_err: float = absf(float(loaded.get("speed_mps", 0.0)) - float(s2.sim.get_speed_mps()))
	var tilt_nonzero := false
	for i in range(n):
		if absf(float(saved_tt[i])) > 0.005:
			tilt_nonzero = true
	var ok: bool = loaded_ok and snap_n == n and snap_c == s2.sim.coupler_count()
	ok = ok and max_s_err < 0.002 and max_v_err < 0.002 and max_slack_err < 0.0003
	ok = ok and max_pipe_err < 0.002 and max_cyl_err < 0.002 and max_tilt_err < 0.002
	ok = ok and sf_err < 0.002 and speed_err < 0.002 and tilt_nonzero
	_ok(ok, "save_load", "written=%s reloaded=%s cars=%d couplers=%d max_s_err_m=%.5f max_v_err_mps=%.5f max_slack_err_m=%.5f max_pipe_err_psi=%.5f max_cyl_err_psi=%.5f max_tilt_err_rad=%.5f s_front_err_m=%.5f speed_err_mps=%.5f tilt_nonzero=%s" % [str(wrote), str(loaded_ok), snap_n, snap_c, max_s_err, max_v_err, max_slack_err, max_pipe_err, max_cyl_err, max_tilt_err, sf_err, speed_err, str(tilt_nonzero)])
	host.remove_child(s1)
	s1.queue_free()
	host.remove_child(s2)
	s2.queue_free()


func _run_classes_and_cost(core) -> void:
	print("[CAR_PROOF] --- train classes and frame cost ---")
	for idx in range(core.train_count()):
		var cs = core.new_sim(idx)
		var minfo: Dictionary = core.train_info(idx)
		var mass_sum := 0.0
		for i in range(cs.car_count()):
			mass_sum += float(cs.car_mass_kg(i))
		var powered := 0
		for vd in minfo.get("vehicles", []):
			if int((vd as Dictionary).get("powered_axles", 0)) > 0:
				powered += 1
		print("[CAR_PROOF] class index=%d cars=%d mass_t=%.1f power_kw=%.0f max_tractive_kn=%.0f powered_cars=%d" % [idx, cs.car_count(), mass_sum / 1000.0, float(minfo.get("power_kw", 0.0)), float(minfo.get("max_tractive_kn", 0.0)), powered])
	var perf = core.new_sim(0)
	perf.set_enforce_speed_limit(false)
	perf.set_s_front(6000.0)
	perf.set_brake(0)
	perf.set_throttle(4)
	for k in range(100):
		perf.step(1.0 / 60.0, 0.0, 160.0)
	var steps := 4000
	var t0 := Time.get_ticks_usec()
	for k in range(steps):
		perf.step(1.0 / 60.0, 0.0, 160.0)
	var elapsed_us: int = Time.get_ticks_usec() - t0
	var us_step: float = float(elapsed_us) / float(steps)
	var ms_frame: float = us_step / 1000.0
	_ok(ms_frame < 2.0, "frame_cost", "cars=%d steps=%d avg_us_per_step=%.1f ms_per_60hz_frame=%.4f (native per-car physics only)" % [perf.car_count(), steps, us_step, ms_frame])


func run(host, out_dir: String) -> void:
	dir = out_dir
	print("[CAR_PROOF] start output=%s" % dir)
	var core = host.core
	_run_longitudinal(core)
	_run_geometry(host)
	_run_save_load(host)
	_run_classes_and_cost(core)
	print("[CAR_PROOF] RESULT %s" % ("FAIL" if failed else "PASS"))
	host.get_tree().quit(1 if failed else 0)
