//! Turns an OpenBVE train folder into the sim's `TrainSpec`.
//!
//! Reads `train.dat`, `train.xml` (when present) and `extensions.cfg`, maps
//! the physics values into `VehiclePhysicsSpec`, and records the `.b3d` body,
//! bogie and cab files for the spawner and cab view.

use super::{extensions, train_dat, xml};
use crate::content;
use crate::physics::{BveAccelCurve, REFERENCE_HEIGHT_M};
use crate::trains::{
    CabSpec, OpenBveBogieSpec, OpenBveVehicleSpec, TrainInfo, TrainKind, TrainSpec, VehicleKind,
    VehiclePhysicsSpec, VehicleSpec,
};
use std::path::{Path, PathBuf};

const G: f32 = 9.80665;
const KPA_TO_PSI: f32 = 0.145_037_77;

/// Resolve a relative path inside `folder`, matching Windows-style names and
/// case-insensitively. Returns None if any segment is missing.
pub fn resolve_file_ci(folder: &Path, rel: &str) -> Option<PathBuf> {
    let rel = rel.trim().trim_matches('"').replace('\\', "/");
    if rel.is_empty() {
        return None;
    }
    let direct = folder.join(&rel);
    if direct.is_file() {
        return Some(direct);
    }
    let mut cur = folder.to_path_buf();
    for seg in rel.split('/').filter(|s| !s.is_empty()) {
        if seg == "." {
            continue;
        }
        if seg == ".." {
            cur.pop();
            continue;
        }
        let direct = cur.join(seg);
        if direct.exists() {
            cur = direct;
            continue;
        }
        let entry = std::fs::read_dir(&cur).ok()?.flatten().find(|e| {
            e.file_name()
                .to_str()
                .is_some_and(|n| n.eq_ignore_ascii_case(seg))
        })?;
        cur = entry.path();
    }
    cur.is_file().then_some(cur)
}

fn find_named(folder: &Path, name: &str) -> Option<PathBuf> {
    resolve_file_ci(folder, name)
}

fn rel_path(folder: &Path, path: &Path) -> String {
    path.strip_prefix(folder)
        .unwrap_or(path)
        .to_string_lossy()
        .replace('\\', "/")
}

fn valid_object(folder: &Path, rel: &str) -> Option<String> {
    let rel = rel.trim().trim_matches('"').replace('\\', "/");
    if rel.is_empty() {
        return None;
    }
    resolve_file_ci(folder, &rel).map(|_| rel)
}

#[derive(Debug, Clone)]
struct PlanBogie {
    object: Option<String>,
    rear_axle_m: f32,
    front_axle_m: f32,
    reversed: bool,
}

impl PlanBogie {
    fn default_pair() -> [PlanBogie; 2] {
        let b = PlanBogie {
            object: None,
            rear_axle_m: -1.0,
            front_axle_m: 1.0,
            reversed: false,
        };
        [b.clone(), b]
    }
}

#[derive(Debug, Clone)]
struct PlanCar {
    length_m: f32,
    width_m: f32,
    height_m: f32,
    mass_t: f32,
    motor: bool,
    frontal_area_m2: f32,
    object: Option<String>,
    reversed: bool,
    /// Car axle points from extensions/train.xml (rear, front); these are the
    /// bogie centre positions.
    car_axles: Option<(f32, f32)>,
    /// [front bogie, rear bogie].
    bogies: [PlanBogie; 2],
    curves: Vec<BveAccelCurve>,
    /// train.xml curves apply to that car only; train.dat curves apply to the
    /// whole train and are shared across the motor cars.
    curves_are_per_car: bool,
    brake_decel_kmh_s: Option<f32>,
}

#[derive(Debug, Clone, Default)]
struct PlanCab {
    panel: Option<String>,
    eye_mm: [f32; 3],
    defined: bool,
    driver_car: usize,
}

#[derive(Debug, Clone)]
struct PlanTrain {
    name: String,
    description: String,
    source_files: Vec<String>,
    cars: Vec<PlanCar>,
    motor_cars: usize,
    static_friction: f32,
    rolling_resistance: f32,
    aero_drag: f32,
    service_pressure_kpa: f32,
    emergency_pressure_kpa: f32,
    brake_pipe_kpa: f32,
    cab: PlanCab,
    warnings: Vec<String>,
}

fn defaults_for_dat(dat: &train_dat::TrainDat) -> Vec<PlanCar> {
    let mask = train_dat::motor_car_mask(
        dat.cars.motor_cars,
        dat.cars.trailer_cars,
        dat.cars.front_is_motor,
    );
    let default_bogies = PlanBogie::default_pair();
    let length = dat.cars.length_m;
    let default_centres = (-(length - 4.3) * 0.5, (length - 4.3) * 0.5);
    mask.iter()
        .enumerate()
        .map(|(i, &motor)| {
            let exposed = if i == 0 {
                dat.cars.exposed_frontal_area_m2
            } else {
                dat.cars.unexposed_frontal_area_m2
            };
            PlanCar {
                length_m: length,
                width_m: dat.cars.width_m,
                height_m: dat.cars.height_m,
                mass_t: if motor {
                    dat.cars.motor_mass_t
                } else {
                    dat.cars.trailer_mass_t
                },
                motor,
                frontal_area_m2: exposed,
                object: None,
                reversed: false,
                car_axles: Some(default_centres),
                bogies: default_bogies.clone(),
                curves: if motor { dat.accel.clone() } else { Vec::new() },
                curves_are_per_car: false,
                brake_decel_kmh_s: Some(dat.performance.decel_kmh_s),
            }
        })
        .collect()
}

fn plan_from_xml(xml_train: &xml::XmlTrain) -> Vec<PlanCar> {
    let default_bogies = PlanBogie::default_pair();
    xml_train
        .cars
        .iter()
        .enumerate()
        .map(|(_, c)| {
            let length = c.length_m.unwrap_or(20.0).clamp(2.0, 60.0);
            let width = c.width_m.unwrap_or(2.8).clamp(1.0, 6.0);
            let height = c.height_m.unwrap_or(3.6).clamp(1.0, 8.0);
            let motor = c.motor.unwrap_or(!c.curves.is_empty());
            let default_centres = (-(length - 4.3) * 0.5, (length - 4.3) * 0.5);
            let make_bogie = |b: &Option<xml::XmlBogie>| -> PlanBogie {
                b.as_ref()
                    .map(|b| PlanBogie {
                        object: b.object.clone(),
                        rear_axle_m: b.rear_axle_m,
                        front_axle_m: b.front_axle_m,
                        reversed: b.reversed,
                    })
                    .unwrap_or_else(|| default_bogies[0].clone())
            };
            PlanCar {
                length_m: length,
                width_m: width,
                height_m: height,
                mass_t: c.mass_kg.map(|m| m / 1000.0).unwrap_or(40.0).max(0.1),
                motor,
                frontal_area_m2: c.frontal_area_m2.unwrap_or(0.65 * width * height).max(0.5),
                object: c.object.clone(),
                reversed: c.reversed,
                car_axles: c.car_axles.or(Some(default_centres)),
                bogies: [make_bogie(&c.front_bogie), make_bogie(&c.rear_bogie)],
                curves: c.curves.clone(),
                curves_are_per_car: true,
                brake_decel_kmh_s: c.brake_decel_kmh_s,
            }
        })
        .collect()
}

fn apply_extensions(
    folder: &Path,
    ext: &extensions::Extensions,
    plan: &mut PlanTrain,
    warnings: &mut Vec<String>,
) {
    for (i, car_plan) in plan.cars.iter_mut().enumerate() {
        let Some(ec) = ext.cars.get(&i) else {
            // Exterior map (outdated but still used by some packs).
            if let Some(obj) = ext.exterior.get(&i) {
                if let Some(valid) = valid_object(folder, obj) {
                    car_plan.object = Some(valid);
                }
            }
            continue;
        };
        if let Some(obj) = &ec.object {
            if let Some(valid) = valid_object(folder, obj) {
                car_plan.object = Some(valid);
            } else {
                warnings.push(format!("Car{i} body object {obj} not found"));
            }
        } else if let Some(obj) = ext.exterior.get(&i) {
            if let Some(valid) = valid_object(folder, obj) {
                car_plan.object = Some(valid);
            } else {
                warnings.push(format!("Exterior{i} object {obj} not found"));
            }
        }
        if let Some(len) = ec.length_m {
            if len >= 2.0 && len <= 60.0 {
                car_plan.length_m = len;
            }
        }
        if let Some(ax) = ec.axles {
            car_plan.car_axles = Some(ax);
        }
        car_plan.reversed = ec.reversed;
        for b in 0..2 {
            let index = i * 2 + b;
            let Some(eb) = ext.bogies.get(&index) else {
                continue;
            };
            if let Some(obj) = &eb.object {
                if let Some(valid) = valid_object(folder, obj) {
                    car_plan.bogies[b].object = Some(valid);
                } else {
                    warnings.push(format!("Bogie{index} object {obj} not found"));
                }
            }
            if let Some((rear, front)) = eb.axles {
                let rear = rear.min(front - 0.1);
                car_plan.bogies[b].rear_axle_m = rear;
                car_plan.bogies[b].front_axle_m = front.max(rear + 0.1);
            }
            car_plan.bogies[b].reversed = eb.reversed;
        }
    }
}

fn merge_plan(folder: &Path) -> Result<PlanTrain, String> {
    let dat_path = find_named(folder, "train.dat");
    let xml_path = find_named(folder, "train.xml");
    let ext_path = find_named(folder, "extensions.cfg");
    let mut source_files = Vec::new();
    for (label, p) in [
        ("train.dat", &dat_path),
        ("train.xml", &xml_path),
        ("extensions.cfg", &ext_path),
    ] {
        if p.is_some() {
            source_files.push(label.to_string());
        }
    }
    if dat_path.is_none() && xml_path.is_none() {
        return Err("no train.dat or train.xml found".to_string());
    }
    let mut warnings: Vec<String> = Vec::new();
    let dat = match &dat_path {
        Some(p) => {
            let text = xml::read_text(p)?;
            Some(train_dat::parse(&text).map_err(|e| {
                format!(
                    "{label}: {e}",
                    label = p
                        .file_name()
                        .and_then(|n| n.to_str())
                        .unwrap_or("train.dat")
                )
            })?)
        }
        None => None,
    };
    let xml_train = match &xml_path {
        Some(p) => {
            let text = xml::read_text(p)?;
            Some(xml::parse_train_xml(&text, folder)?)
        }
        None => None,
    };
    let ext = ext_path
        .as_ref()
        .and_then(|p| xml::read_text(p).ok())
        .map(|t| extensions::parse(&t))
        .unwrap_or_default();

    let mut plan = PlanTrain {
        name: String::new(),
        description: String::new(),
        source_files,
        cars: Vec::new(),
        motor_cars: 1,
        static_friction: 0.35,
        rolling_resistance: 0.0025,
        aero_drag: 1.1,
        service_pressure_kpa: 480.0,
        emergency_pressure_kpa: 480.0,
        brake_pipe_kpa: 490.0,
        cab: PlanCab::default(),
        warnings: Vec::new(),
    };
    if let Some(x) = &xml_train {
        plan.cars = plan_from_xml(x);
        plan.name = x
            .name
            .clone()
            .or_else(|| x.description.clone())
            .unwrap_or_default();
        plan.description = x.description.clone().unwrap_or_default();
        plan.cab.driver_car = x.driver_car;
        if let Some(v) = x.service_pressure_kpa {
            plan.service_pressure_kpa = v;
        }
        if let Some(v) = x.emergency_pressure_kpa {
            plan.emergency_pressure_kpa = v;
        }
        if let Some(v) = x.brake_pipe_kpa {
            plan.brake_pipe_kpa = v;
        }
        if let Some(v) = x.static_friction {
            plan.static_friction = v;
        }
        if let Some(v) = x.rolling_resistance {
            plan.rolling_resistance = v;
        }
        if let Some(v) = x.aero_drag {
            plan.aero_drag = v;
        }
        warnings.extend(x.warnings.iter().cloned());
        // Interior view and driver position from the driver car.
        let drv = x.driver_car.min(x.cars.len().saturating_sub(1));
        if let Some(c) = x.cars.get(drv) {
            if let Some(view) = &c.interior_view {
                plan.cab.panel = valid_object(folder, view);
                if plan.cab.panel.is_none() {
                    warnings.push(format!("InteriorView {view} not found"));
                }
            }
            if let Some(pos) = c.driver_position {
                // train.xml DriverPosition is relative to the car centre, while
                // PlanCab stores the train.dat convention (from the car front).
                let length = c.length_m.unwrap_or(20.0).clamp(2.0, 60.0);
                plan.cab.eye_mm = [
                    pos[0] * 1000.0,
                    pos[1] * 1000.0,
                    (pos[2] - length * 0.5) * 1000.0,
                ];
                plan.cab.defined = true;
            }
        }
    }
    if let Some(d) = &dat {
        if let Some(w) = &d.identifier_warning {
            warnings.push(w.clone());
        }
        if plan.cars.is_empty() {
            plan.cars = defaults_for_dat(d);
        }
        plan.static_friction = if xml_train.as_ref().and_then(|x| x.static_friction).is_some() {
            plan.static_friction
        } else {
            d.performance.static_friction
        };
        plan.rolling_resistance = if xml_train
            .as_ref()
            .and_then(|x| x.rolling_resistance)
            .is_some()
        {
            plan.rolling_resistance
        } else {
            d.performance.rolling_resistance
        };
        plan.aero_drag = if xml_train.as_ref().and_then(|x| x.aero_drag).is_some() {
            plan.aero_drag
        } else {
            d.performance.aero_drag
        };
        if xml_train.is_none() {
            plan.service_pressure_kpa = d.pressure.service_kpa;
            plan.emergency_pressure_kpa = d.pressure.emergency_kpa;
            plan.brake_pipe_kpa = d.pressure.brake_pipe_kpa;
            plan.cab.eye_mm = [d.cab.x_mm, d.cab.y_mm, d.cab.z_mm];
            plan.cab.defined = d.cab.defined;
            plan.cab.driver_car = d.cab.driver_car;
        } else {
            // XML may omit brake decel on cars; use train.dat's performance.
            for car in &mut plan.cars {
                if car.brake_decel_kmh_s.is_none() {
                    car.brake_decel_kmh_s = Some(d.performance.decel_kmh_s);
                }
            }
        }
        // Fill in any extension-less body object with the conventional
        // OpenBVE default `train.b3d`.
        for car in &mut plan.cars {
            if car.object.is_none() {
                if let Some(valid) = valid_object(folder, "train.b3d") {
                    car.object = Some(valid);
                }
            }
            if car.curves.is_empty() && car.motor {
                car.curves = d.accel.clone();
            }
        }
        if plan.cab.panel.is_none() && xml_train.is_none() {
            // classic 3D cab panel.animated; the driver car from #CAB is used
            if let Some(valid) = valid_object(folder, "panel.animated") {
                plan.cab.panel = Some(valid);
            } else if let Some(valid) = valid_object(folder, "panel.animated.xml") {
                plan.cab.panel = Some(valid);
            }
        }
    }
    if plan.cars.is_empty() {
        return Err("no cars could be built from the train files".to_string());
    }
    if plan.name.trim().is_empty() {
        plan.name = folder
            .file_name()
            .and_then(|n| n.to_str())
            .unwrap_or("OpenBVE train")
            .replace('_', " ");
    }
    if plan.cab.panel.is_none() {
        // A B3D cab might still be named directly by panel.animated in XML
        // trains, or absent altogether.
        warnings.push("no usable cab file found; cab view will use the clean fallback".to_string());
    }
    plan.cab.driver_car = plan.cab.driver_car.min(plan.cars.len().saturating_sub(1));
    apply_extensions(folder, &ext, &mut plan, &mut warnings);
    // Ensure bodies and bogies missing after extensions are reported once more.
    for (i, car) in plan.cars.iter().enumerate() {
        if car.object.is_none() {
            warnings.push(format!("Car{i} has no body .b3d object"));
        }
    }
    plan.motor_cars = plan.cars.iter().filter(|c| c.motor).count().max(1);
    plan.warnings.extend(warnings);
    Ok(plan)
}

/// Load one OpenBVE train folder into the sim's `TrainInfo`.
pub fn load_train_folder(folder: &Path) -> Result<TrainInfo, String> {
    let folder = folder
        .canonicalize()
        .unwrap_or_else(|_| folder.to_path_buf());
    let plan = merge_plan(&folder)?;
    let total_mass_kg: f32 = plan.cars.iter().map(|c| c.mass_t * 1000.0).sum();
    let motor_cars = plan.motor_cars.max(1);
    let max_speed_kmh = plan
        .cars
        .iter()
        .flat_map(|c| c.curves.iter())
        .map(|c| c.v2)
        .fold(0.0_f32, f32::max)
        .clamp(30.0, 400.0);
    // Estimate whole-train power and tractive effort from the curves so the
    // HUD and train picker show realistic totals.
    let mut power_w = 0.0_f32;
    let mut max_tractive_n = 0.0_f32;
    let mut max_brake_n = 0.0_f32;
    let decel_mps2 = plan
        .cars
        .iter()
        .filter_map(|c| c.brake_decel_kmh_s)
        .fold(None, |acc: Option<f32>, d| {
            Some(acc.map_or(d, |a| a.max(d)))
        })
        .unwrap_or(1.0)
        / 3.6;
    for car in &plan.cars {
        if car.motor {
            if car.curves_are_per_car {
                let car_mass = car.mass_t * 1000.0;
                let mut car_force = 0.0_f32;
                let mut car_power = 0.0_f32;
                for curve in &car.curves {
                    car_force = car_force.max(curve.acceleration_mps2(0.0) * car_mass);
                    let v1 = curve.v1 / 3.6;
                    let a1 = curve.acceleration_mps2(v1);
                    car_power = car_power.max(a1 * car_mass * v1);
                    let v2 = curve.v2 / 3.6;
                    car_power = car_power.max(curve.acceleration_mps2(v2) * car_mass * v2);
                }
                max_tractive_n += car_force;
                power_w += car_power;
            } else {
                for curve in &car.curves {
                    let a0 = curve.acceleration_mps2(0.0);
                    max_tractive_n = max_tractive_n.max(a0 * total_mass_kg);
                    let v1 = curve.v1 / 3.6;
                    let a1 = curve.acceleration_mps2(v1);
                    power_w = power_w.max(a1 * total_mass_kg * v1);
                    let v2 = curve.v2 / 3.6;
                    power_w = power_w.max(curve.acceleration_mps2(v2) * total_mass_kg * v2);
                }
            }
        }
        max_brake_n += car.mass_t * 1000.0 * decel_mps2;
    }
    power_w = power_w.max(1.0);
    let spec_total_power_kw = power_w / 1000.0;
    let spec_total_traction_kn = max_tractive_n.max(1.0) / 1000.0;
    let spec_total_brake_kn = max_brake_n.max(1.0) / 1000.0;

    // First pass: build vehicles without cab, then calculate centre offsets
    // and attach the driver cab relative to the leading vehicle.
    let mut vehicles: Vec<VehicleSpec> = Vec::new();
    for (i, car) in plan.cars.iter().enumerate() {
        let mass_kg = (car.mass_t * 1000.0).max(1000.0);
        let bogie_default = (-(car.length_m - 4.3) * 0.5, (car.length_m - 4.3) * 0.5);
        let (rear_centre, front_centre) = car.car_axles.unwrap_or(bogie_default);
        let rear_centre = rear_centre.min(front_centre - 0.5);
        let front_centre = front_centre.max(rear_centre + 0.5);
        let rear_axle_offsets = &car.bogies[1];
        let front_axle_offsets = &car.bogies[0];
        let mut axle_offsets = vec![
            rear_centre + rear_axle_offsets.rear_axle_m,
            rear_centre + rear_axle_offsets.front_axle_m,
            front_centre + front_axle_offsets.rear_axle_m,
            front_centre + front_axle_offsets.front_axle_m,
        ];
        axle_offsets.sort_by(|a, b| a.total_cmp(b));
        let bogie_centre_length = (front_centre - rear_centre).max(1.0);
        let rigid_wheelbase = (front_axle_offsets.front_axle_m - front_axle_offsets.rear_axle_m)
            .abs()
            .max(0.5);
        let aero_c = 0.5 * 1.225 * plan.aero_drag.max(0.0) * car.frontal_area_m2;
        let rolling_a = plan.rolling_resistance.max(0.0) * mass_kg * G;
        let bve_decel_mps2 = car.brake_decel_kmh_s.unwrap_or(1.0) / 3.6;
        let is_driver = i == plan.cab.driver_car;
        let kind = if car.motor {
            VehicleKind::Loco
        } else if is_driver {
            VehicleKind::DmuCar
        } else {
            VehicleKind::Coach
        };
        let power_kw = if car.motor {
            power_w / motor_cars as f32 / 1000.0
        } else {
            0.0
        };
        let traction_kn = if car.motor {
            let a0 = car
                .curves
                .first()
                .map(|c| c.acceleration_mps2(0.0))
                .unwrap_or(0.0);
            a0 * total_mass_kg / motor_cars as f32 / 1000.0
        } else {
            0.0
        };
        let physics = VehiclePhysicsSpec {
            mass_t: Some(mass_kg / 1000.0),
            power_kw: Some(power_kw),
            max_tractive_kn: Some(traction_kn),
            max_brake_kn: Some(mass_kg * bve_decel_mps2 / 1000.0),
            max_speed_kmh: Some(max_speed_kmh),
            length_carbody_m: Some(car.length_m),
            length_coupler_face_m: Some(car.length_m),
            bogie_centre_length_m: Some(bogie_centre_length),
            bogie_count: Some(2),
            axle_offsets_m: Some(axle_offsets),
            powered_axles: Some(if car.motor { 4 } else { 0 }),
            wheel_radius_m: Some(0.42),
            rigid_wheelbase_m: Some(rigid_wheelbase),
            tilting: Some(false),
            electric: Some(true),
            type_: Some(if car.motor { "Engine" } else { "Passenger" }.to_string()),
            davis_a_n: Some(rolling_a),
            davis_b_n_per_ms: Some(0.0),
            davis_c_n_per_ms2: Some(aero_c),
            frontal_area_m2: Some(car.frontal_area_m2),
            drag_constant: Some(0.0025 * plan.aero_drag),
            max_cylinder_pressure_psi: Some(plan.emergency_pressure_kpa * KPA_TO_PSI),
            reference_pressure_psi: Some(plan.service_pressure_kpa.max(1.0) * KPA_TO_PSI),
            cylinder_spring_pressure_psi: Some(0.0),
            brake_pipe_pressure_psi: Some(plan.brake_pipe_kpa.max(1.0) * KPA_TO_PSI),
            skid_friction: Some(plan.static_friction),
            adhesion_multiplier: Some(1.0),
            r0_x_m: Some(0.0),
            bve_accel_curves: if car.motor && !car.curves.is_empty() {
                Some(car.curves.clone())
            } else {
                None
            },
            bve_train_mass_kg: Some(if car.curves_are_per_car {
                mass_kg
            } else {
                total_mass_kg
            }),
            bve_motor_cars: Some(if car.curves_are_per_car {
                1
            } else {
                motor_cars
            }),
            bve_brake_decel_mps2: Some(bve_decel_mps2),
            ..Default::default()
        };
        let b3d_bogies = vec![
            OpenBveBogieSpec {
                object: car.bogies[0].object.clone(),
                rear_axle_m: car.bogies[0].rear_axle_m,
                front_axle_m: car.bogies[0].front_axle_m,
                centre_z_m: front_centre,
                reversed: car.bogies[0].reversed,
                has_object: car.bogies[0].object.is_some(),
            },
            OpenBveBogieSpec {
                object: car.bogies[1].object.clone(),
                rear_axle_m: car.bogies[1].rear_axle_m,
                front_axle_m: car.bogies[1].front_axle_m,
                centre_z_m: rear_centre,
                reversed: car.bogies[1].reversed,
                has_object: car.bogies[1].object.is_some(),
            },
        ];
        vehicles.push(VehicleSpec {
            kind,
            length_m: car.length_m,
            livery: crate::trains::Livery::Gbrf,
            label: format!("{} car {}", plan.name, i + 1),
            shape: car.object.clone(),
            shape_folder: Some(folder.clone()),
            physics,
            sound_sms: Vec::new(),
            cab: None,
            openbve: Some(OpenBveVehicleSpec {
                folder: folder.clone(),
                body: car.object.clone(),
                bogies: b3d_bogies,
                reversed: car.reversed,
                motor: car.motor,
            }),
        });
    }
    // Attach the OpenBVE cab to the driver car and compute its eye relative to
    // the leading vehicle's centre (the cab view camera root).
    let driver_idx = plan.cab.driver_car.min(vehicles.len() - 1);
    if let Some(panel) = &plan.cab.panel {
        let mut centres: Vec<f32> = Vec::with_capacity(vehicles.len());
        let mut running = vehicles[0].length_m * 0.5;
        for (i, v) in vehicles.iter().enumerate() {
            if i > 0 {
                running += (vehicles[i - 1].length_m + v.length_m) * 0.5;
            }
            centres.push(running);
        }
        let car_offset_m = -(centres[driver_idx] - centres[0]);
        let driver_length = vehicles[driver_idx].length_m;
        let eye = plan.cab.eye_mm;
        let eye_local = [
            eye[0] / 1000.0,
            eye[1] / 1000.0 - REFERENCE_HEIGHT_M,
            eye[2] / 1000.0 + driver_length * 0.5 + car_offset_m,
        ];
        vehicles[driver_idx].cab = Some(CabSpec {
            builtin: None,
            cabview: None,
            shape_3d: Some(panel.clone()),
            head_pos: Some(eye_local),
            rotation_limit: Some([38.0, 75.0, 0.0]),
            start_direction: Some([0.0, 0.0, 0.0]),
            head_out: None,
            folder: Some(folder.clone()),
            b3d: true,
            b3d_car_offset_m: car_offset_m,
        });
    }
    let name = format!("{} (OpenBVE)", plan.name.trim());
    let files = plan.source_files.join(", ");
    let body_list: Vec<String> = vehicles
        .iter()
        .enumerate()
        .map(|(i, v)| {
            let b = v
                .shape
                .clone()
                .unwrap_or_else(|| "(missing body)".to_string());
            format!("car {i}: {b}")
        })
        .collect();
    let bogie_count: usize = vehicles
        .iter()
        .filter_map(|v| v.openbve.as_ref())
        .map(|o| o.bogies.iter().filter(|b| b.has_object).count())
        .sum();
    let cab_line = plan
        .cab
        .panel
        .as_ref()
        .map(|p| format!("cab {p} (driver car {driver_idx})"))
        .unwrap_or_else(|| "no usable cab; clean fallback".to_string());
    let description = format!(
        "OpenBVE train from {} [{}]. {} car(s), {} motor, {:.0} kW, {:.0} kN tractive, {:.1} t, {:.0} km/h, {:.1} m/s² brake. {}.",
        folder.file_name().and_then(|n| n.to_str()).unwrap_or("?"),
        files,
        vehicles.len(),
        plan.motor_cars,
        spec_total_power_kw,
        spec_total_traction_kn,
        total_mass_kg / 1000.0,
        max_speed_kmh,
        decel_mps2,
        cab_line,
    );
    for (i, v) in vehicles.iter().enumerate() {
        let b = v.openbve.as_ref();
        let bogies = b
            .map(|b| b.bogies.iter().filter(|x| x.has_object).count())
            .unwrap_or(0);
        content::info(
            "Trains",
            format!(
                "OpenBVE {name}: car {i} {} {:.1} m {:.1} t, body {}, {} bogie(s)",
                if v.openbve.as_ref().is_some_and(|o| o.motor) {
                    "motor"
                } else {
                    "trailer"
                },
                v.length_m,
                v.physics.mass_t.unwrap_or(0.0),
                v.shape.as_deref().unwrap_or("MISSING"),
                bogies
            ),
        );
    }
    content::info(
        "Trains",
        format!(
            "OpenBVE {name}: files [{}], body parts [{}], {bogie_count} bogie object(s) with wheels on the rails, {}, acceleration curves {} x{} notch(es), brake {:.1} km/h/s ({} kPa), doors static (no door state), front car {}.",
            files,
            body_list.join("; "),
            cab_line,
            plan.cars
                .iter()
                .filter(|c| c.motor)
                .map(|c| c.curves.len())
                .max()
                .unwrap_or(0),
            motor_cars,
            decel_mps2 * 3.6,
            plan.service_pressure_kpa,
            if plan.motor_cars > 0 {
                "distribution from files"
            } else {
                "trailer"
            },
        ),
    );
    for warning in &plan.warnings {
        content::problem("Trains", format!("OpenBVE {name}: {warning}"));
    }
    let info = TrainInfo {
        name,
        description,
        spec: TrainSpec {
            name: plan.name.clone(),
            number: "BVE".to_string(),
            description: String::new(),
            kind: TrainKind::Electric,
            mass_kg: total_mass_kg,
            power_kw: spec_total_power_kw,
            max_tractive_kn: spec_total_traction_kn,
            max_brake_kn: spec_total_brake_kn,
            max_speed_kmh,
            vehicles,
        },
    };
    Ok(info)
}

fn collect_train_folders(folder: &Path, out: &mut Vec<PathBuf>, depth: usize) {
    if depth > 6 || out.len() >= 200 {
        return;
    }
    if find_named(folder, "train.dat").is_some() || find_named(folder, "train.xml").is_some() {
        out.push(folder.to_path_buf());
        // A train folder's subfolders hold objects, not more trains.
        return;
    }
    let Ok(entries) = std::fs::read_dir(folder) else {
        return;
    };
    let mut dirs: Vec<PathBuf> = entries
        .flatten()
        .map(|e| e.path())
        .filter(|p| p.is_dir())
        .collect();
    dirs.sort();
    for dir in dirs {
        let name = dir.file_name().and_then(|n| n.to_str()).unwrap_or("");
        if name.starts_with('.') {
            continue;
        }
        collect_train_folders(&dir, out, depth + 1);
    }
}

/// Scan a content folder (and its subfolders) for OpenBVE train folders.
pub fn load_trains(folder: &Path) -> Vec<TrainInfo> {
    let mut folders = Vec::new();
    collect_train_folders(folder, &mut folders, 0);
    let mut out = Vec::new();
    for path in folders {
        if let Some(info) = load_bundled_train(&path) {
            out.push(info);
        }
    }
    out
}

fn load_bundled_train(path: &Path) -> Option<TrainInfo> {
    match load_train_folder(path) {
        Ok(info) => Some(info),
        Err(error) => {
            content::problem(
                "Trains",
                format!("OpenBVE train folder {} skipped: {error}", path.display()),
            );
            None
        }
    }
}

/// Add the bundled self-made OpenBVE sample train to the picker when present.
pub fn add_bundled(trains: &mut crate::trains::TrainCatalog, folder: &Path) {
    if folder.is_dir() {
        if let Some(info) = load_bundled_train(folder) {
            content::info(
                "Trains",
                format!(
                    "OpenBVE bundled sample: {} from {}",
                    info.name,
                    folder.display()
                ),
            );
            trains.trains.push(info);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    use crate::openbve::b3d;

    fn sample_folder() -> PathBuf {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("assets/openbve/SampleTrain")
    }

    #[test]
    fn loads_sample_train_with_physics_and_parts() {
        let folder = sample_folder();
        let info = load_train_folder(&folder).expect("sample train loads");
        assert!(info.name.contains("OpenBVE"));
        let spec = info.spec;
        assert_eq!(spec.vehicles.len(), 2);
        assert!(spec.mass_kg > 70_000.0);
        let p0 = spec.vehicle_physics(0);
        assert!(p0.is_powered());
        assert!(p0.bve_accel_curves.is_some());
        assert!((p0.bve_train_mass_kg - spec.mass_kg).abs() < 1.0);
        let p1 = spec.vehicle_physics(1);
        assert!(!p1.is_powered());
        assert!(p1.bve_brake_decel_mps2.unwrap() > 0.5);
        // Both cars carry their OpenBVE body and bogie objects.
        for v in &spec.vehicles {
            let o = v.openbve.as_ref().expect("openbve part");
            assert_eq!(o.body.as_deref(), Some("Body/emu_body.b3d"));
            assert_eq!(o.bogies.len(), 2);
            assert!(o.bogies.iter().all(|b| b.has_object));
        }
        let cab = spec
            .vehicles
            .iter()
            .find_map(|v| v.cab.as_ref())
            .expect("sample has cab");
        assert!(cab.b3d);
        assert_eq!(cab.shape_3d.as_deref(), Some("panel.animated"));
        let eye = cab.head_pos.unwrap();
        assert!(eye[0] < 0.0 && eye[1] > 2.0 && eye[2] > 8.0, "eye {eye:?}");
    }

    #[test]
    fn traction_and_brake_follow_openbve_values() {
        let info = load_train_folder(&sample_folder()).unwrap();
        let spec = info.spec;
        let p0 = spec.vehicle_physics(0);
        let p1 = spec.vehicle_physics(1);
        let curves = p0.bve_accel_curves.as_ref().unwrap();
        // Full throttle selects the last power notch curve.
        let expected_total = curves.last().unwrap().acceleration_mps2(0.0) * p0.bve_train_mass_kg;
        let f0 = crate::physics::traction_force_n(&p0, 1.0, 0.0);
        let f1 = crate::physics::traction_force_n(&p1, 1.0, 0.0);
        assert!(
            (f0 + f1 - expected_total).abs() < 1.0,
            "total {f0} + {f1} vs {expected_total}"
        );
        // Brake force scales with cylinder pressure and the service decel.
        let decel = p0.bve_brake_decel_mps2.unwrap();
        let b_full =
            crate::physics::brakes::brake_retard_force_n(&p0, p0.reference_pressure_psi, 10.0, 1.0);
        assert!((b_full - p0.mass_kg * decel).abs() < 1.0, "{b_full}");
        let b_half = crate::physics::brakes::brake_retard_force_n(
            &p0,
            p0.reference_pressure_psi * 0.5,
            10.0,
            1.0,
        );
        assert!((b_half - b_full * 0.5).abs() < 1.0);
    }

    #[test]
    fn train_xml_folder_loads_without_train_dat() {
        let dir = std::env::temp_dir().join(format!("ow_openbve_xml_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(dir.join("Body")).unwrap();
        std::fs::write(dir.join("Body/car.b3d"), "[MeshBuilder]\nCube 1,1,1\n").unwrap();
        std::fs::write(
            dir.join("train.xml"),
            r#"<Train>
  <Name>XML Sample</Name>
  <Description>XML sample train</Description>
  <DriverCar>0</DriverCar>
  <Car>
    <Length>21</Length><Width>2.8</Width><Height>3.5</Height>
    <Mass>40000</Mass><MotorCar>true</MotorCar>
    <Object>Body/car.b3d</Object>
    <RearAxle>-6</RearAxle><FrontAxle>6</FrontAxle>
    <FrontBogie><Object>Body/car.b3d</Object><RearAxle>-1</RearAxle><FrontAxle>1</FrontAxle></FrontBogie>
    <RearBogie><Object>Body/car.b3d</Object><RearAxle>-1</RearAxle><FrontAxle>1</FrontAxle></RearBogie>
    <Power><AccelerationCurves><OpenBVE>
      <StageZeroAcceleration>1.2</StageZeroAcceleration>
      <StageOneAcceleration>0.7</StageOneAcceleration>
      <StageOneSpeed>12</StageOneSpeed>
      <StageTwoSpeed>30</StageTwoSpeed>
      <StageTwoExponent>1.3</StageTwoExponent>
    </OpenBVE></AccelerationCurves></Power>
    <Brake><Deceleration>3.0</Deceleration></Brake>
    <InteriorView>Body/car.b3d</InteriorView>
    <DriverPosition>-0.8, 2.5, 9.0</DriverPosition>
  </Car>
  <Brake><BrakeCylinder><ServiceMaximumPressure>480000</ServiceMaximumPressure></BrakeCylinder></Brake>
</Train>"#,
        )
        .unwrap();
        let info = load_train_folder(&dir).expect("xml train loads");
        assert!(info.name.contains("XML Sample"));
        assert_eq!(info.spec.vehicles.len(), 1);
        let p = info.spec.vehicle_physics(0);
        assert!((p.mass_kg - 40_000.0).abs() < 1.0);
        assert!((p.bve_brake_decel_mps2.unwrap() - 3.0 / 3.6).abs() < 1e-4);
        assert!(p.bve_accel_curves.is_some());
        // train.xml curves are per car and in km/h/s: 1.2 km/h/s * 40 t.
        let curves = p.bve_accel_curves.as_ref().unwrap();
        assert!((curves[0].a0 - 1.2).abs() < 1e-4);
        let force = crate::physics::traction_force_n(&p, 1.0, 0.0);
        assert!((force - (1.2 / 3.6) * 40_000.0).abs() < 5.0, "{force}");
        let cab = info.spec.vehicles[0].cab.as_ref().expect("xml cab");
        assert!(cab.b3d);
        // DriverPosition in train.xml is relative to the car centre.
        let eye = cab.head_pos.unwrap();
        assert!((eye[2] - 9.0).abs() < 1e-3, "eye {eye:?}");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn missing_cab_logs_and_falls_back_without_crash() {
        let dir = std::env::temp_dir().join(format!("ow_openbve_nocab_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(
            dir.join("train.dat"),
            "OPENBVE\n#ACCELERATION\n1,1,20,60,1\n#PERFORMANCE\n2 0.35 0 0.0025 1.1\n#CAR\n30 1 30 0 20 1\n#CAB\n-800 2700 -900 0\n",
        )
        .unwrap();
        let info = load_train_folder(&dir).expect("train without cab loads");
        assert!(info.spec.vehicles[0].cab.is_none());
        assert!(info.spec.vehicles[0].openbve.is_some());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn b3d_sample_files_parse() {
        let folder = sample_folder();
        let body = xml::read_text(&folder.join("Body/emu_body.b3d")).unwrap();
        let m = b3d::parse(&body);
        assert!(m.vertex_count > 100, "verts {}", m.vertex_count);
        assert!(m.face_count >= 12, "faces {}", m.face_count);
        assert!(m.parts.len() >= 4);
        assert!(m.textures.iter().any(|t| t.contains("body.png")));
        let bogie = xml::read_text(&folder.join("Bogie/bogie.b3d")).unwrap();
        let mb = b3d::parse(&bogie);
        assert!(mb.vertex_count > 50);
        assert!(mb.parts.len() >= 2);
        let cab = xml::read_text(&folder.join("Cab/cab.b3d")).unwrap();
        let mc = b3d::parse(&cab);
        assert!(mc.face_count > 5);
        assert!(mc.vertex_count > 20);
    }
}
