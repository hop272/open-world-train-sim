extends Node3D
# Visual rig for one train: the C++ TrainModel (vehicles with wheels) plus
# the 3D cab interior, placed on a track path.

var core
var index := 1
var model
var train_look
var cab
var lead_vehicle: Node3D
var cab_info := {}
var cab_vehicle_index := 0
var _lead_body: Array = []
var _bogie_half: Array = []


func setup(core_obj, train_index: int) -> void:
	core = core_obj
	index = train_index
	model = core.build_train(index)
	add_child(model)
	train_look = load("res://core/train_look.gd").new()
	train_look.apply(model)
	var info: Dictionary = core.train_info(index)
	lead_vehicle = model.vehicle(0)
	_bogie_half.clear()
	for vd in info.get("vehicles", []):
		var bcl: float = float((vd as Dictionary).get("bogie_centre_length_m", 0.0))
		var rwb: float = float((vd as Dictionary).get("rigid_wheelbase_m", 2.4384))
		var half: float = 0.5 * bcl if bcl > 0.0 else 0.5 * rwb
		_bogie_half.append(maxf(half, 0.5))
	var cab_id: String = str(info["cab"])
	cab_info = core.cab_info(cab_id)
	cab = core.build_cab(cab_id)
	lead_vehicle.add_child(cab)
	cab.position = Vector3.ZERO
	cab.visible = false
	# Direct MeshInstance3D children of the leading vehicle are its outer
	# shell (the wheels sit under axle pivots).
	for c in lead_vehicle.get_children():
		if c is MeshInstance3D or c is Label3D:
			_lead_body.append(c)


# Put every vehicle on the line at its own position along the path. Each
# body is fitted through its front and rear bogie rail heights, so it pitches
# on gradients and follows the chord of a curve without floating or sinking.
func place(sim, path, car_s_override = null, wheel_m_override = null) -> void:
	var n: int = model.vehicle_count()
	var use_override: bool = car_s_override is PackedFloat32Array and (car_s_override as PackedFloat32Array).size() >= n
	for i in range(n):
		var v: Node3D = model.vehicle(i)
		var cs: float = float(car_s_override[i]) if use_override else sim.car_s(i)
		var half: float = float(_bogie_half[i]) if i < _bogie_half.size() else 0.0
		v.global_transform = path.transform_vehicle(cs, half)
		if sim.has_method("set_car_tilt_rad"):
			sim.set_car_tilt_rad(i, path.bogie_tilt(cs, half))
	var wheel_m: float = sim.wheel_distance_m()
	if wheel_m_override != null:
		wheel_m = float(wheel_m_override)
	model.set_wheel_distance(wheel_m)


func update_cab(sim) -> void:
	if cab == null:
		return
	cab.refresh(sim.get_throttle(), sim.get_brake(), sim.get_reverser(), sim.speed_kmh(), sim.brake_pipe_psi(), sim.brake_cyl_psi(), sim.main_res_psi(), sim.amps(), sim.fuel_pct(), sim.load_pct())


func set_cab_visible(v: bool) -> void:
	if cab != null:
		cab.visible = v
	# In cab view the leading vehicle's outer shell is hidden: the cab sits
	# inside it and the shell has no interior faces, so hiding it keeps the
	# view out of the cab windows clear.
	for b in _lead_body:
		var n3: Node3D = b
		n3.visible = not v


func cab_eye_global() -> Vector3:
	return lead_vehicle.global_transform * (cab_info["eye_point"] as Vector3)


func vehicle_transform(i: int) -> Transform3D:
	var v: Node3D = model.vehicle(i)
	return v.global_transform
