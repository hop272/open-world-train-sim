//! Parser for OpenBVE `train.dat` files (documented legacy format).

use crate::physics::BveAccelCurve;

#[derive(Debug, Clone)]
pub struct Performance {
    pub decel_kmh_s: f32,
    pub static_friction: f32,
    pub rolling_resistance: f32,
    pub aero_drag: f32,
}

impl Default for Performance {
    fn default() -> Self {
        Self {
            decel_kmh_s: 1.0,
            static_friction: 0.35,
            rolling_resistance: 0.0025,
            aero_drag: 1.1,
        }
    }
}

#[derive(Debug, Clone)]
pub struct Pressure {
    pub service_kpa: f32,
    pub emergency_kpa: f32,
    pub main_reservoir_min_kpa: f32,
    pub main_reservoir_max_kpa: f32,
    pub brake_pipe_kpa: f32,
}

impl Default for Pressure {
    fn default() -> Self {
        Self {
            service_kpa: 480.0,
            emergency_kpa: 480.0,
            main_reservoir_min_kpa: 690.0,
            main_reservoir_max_kpa: 780.0,
            brake_pipe_kpa: 490.0,
        }
    }
}

#[derive(Debug, Clone)]
pub struct Handle {
    pub handle_type: i32,
    pub power_notches: usize,
    pub brake_notches: usize,
}

impl Default for Handle {
    fn default() -> Self {
        Self {
            handle_type: 0,
            power_notches: 1,
            brake_notches: 1,
        }
    }
}

#[derive(Debug, Clone, Default)]
pub struct Cab {
    pub x_mm: f32,
    pub y_mm: f32,
    pub z_mm: f32,
    pub driver_car: usize,
    pub defined: bool,
}

#[derive(Debug, Clone)]
pub struct Cars {
    pub motor_mass_t: f32,
    pub motor_cars: usize,
    pub trailer_mass_t: f32,
    pub trailer_cars: usize,
    pub length_m: f32,
    pub front_is_motor: bool,
    pub width_m: f32,
    pub height_m: f32,
    pub centre_of_mass_height_m: f32,
    pub exposed_frontal_area_m2: f32,
    pub unexposed_frontal_area_m2: f32,
}

impl Default for Cars {
    fn default() -> Self {
        let width = 2.6_f32;
        let height = 3.6_f32;
        Self {
            motor_mass_t: 40.0,
            motor_cars: 1,
            trailer_mass_t: 40.0,
            trailer_cars: 0,
            length_m: 20.0,
            front_is_motor: true,
            width_m: width,
            height_m: height,
            centre_of_mass_height_m: 1.6,
            exposed_frontal_area_m2: 0.65 * width * height,
            unexposed_frontal_area_m2: 0.2 * width * height,
        }
    }
}

#[derive(Debug, Clone)]
pub struct TrainDat {
    pub legacy_accel: bool,
    pub accel: Vec<BveAccelCurve>,
    pub performance: Performance,
    pub pressure: Pressure,
    pub handle: Handle,
    pub cab: Cab,
    pub cars: Cars,
    pub brake_type: i32,
    /// Set when the first-line identifier is not one of the documented values.
    /// OpenBVE reports that and assumes the 2.0 format.
    pub identifier_warning: Option<String>,
}

fn nums(rest: &str) -> Vec<f32> {
    rest.split(|c: char| c == ',' || c.is_whitespace())
        .filter(|s| !s.is_empty())
        .filter_map(|s| s.parse::<f32>().ok())
        .filter(|v| v.is_finite())
        .collect()
}

/// Parse a `train.dat` text. `identifier_override` is only used by tests.
pub fn parse(text: &str) -> Result<TrainDat, String> {
    let text = text.strip_prefix('\u{feff}').unwrap_or(text);
    let mut lines = text.lines();
    let identifier = loop {
        match lines.next() {
            Some(line) if line.trim().is_empty() => continue,
            Some(line) => break line.trim().to_string(),
            None => return Err("train.dat is empty".to_string()),
        }
    };
    let upper_id = identifier.to_ascii_uppercase();
    let legacy_accel = upper_id.starts_with("BVE121") || upper_id.starts_with("BVE122");
    let known = upper_id.starts_with("BVE12")
        || upper_id.starts_with("BVE120")
        || upper_id.starts_with("BVE121")
        || upper_id.starts_with("BVE122")
        || upper_id.starts_with("BVE200")
        || upper_id.starts_with("OPENBVE");
    let identifier_warning = if known {
        None
    } else {
        Some(format!(
            "train.dat identifier '{identifier}' is not a documented value; assuming format 2.0"
        ))
    };
    let mut dat = TrainDat {
        legacy_accel,
        accel: Vec::new(),
        performance: Performance::default(),
        pressure: Pressure::default(),
        handle: Handle::default(),
        cab: Cab::default(),
        cars: Cars::default(),
        brake_type: 0,
        identifier_warning,
    };
    let mut section = String::new();
    let mut index = 0usize;
    for raw in lines {
        let line = raw.split(';').next().unwrap_or("").trim();
        if line.is_empty() {
            continue;
        }
        if let Some(head) = line.strip_prefix('#') {
            let mut parts = head.splitn(2, char::is_whitespace);
            section = parts.next().unwrap_or("").trim().to_ascii_uppercase();
            index = 0;
            if let Some(rest) = parts.next().map(str::trim).filter(|s| !s.is_empty()) {
                // Be lenient with sections written on the same line: for the
                // fixed-field sections each number is one field; an
                // acceleration entry is one comma-separated curve.
                if section == "ACCELERATION" {
                    let v = nums(rest);
                    for chunk in v.chunks(5) {
                        if chunk.len() >= 5 {
                            let line = format!(
                                "{},{},{},{},{}",
                                chunk[0], chunk[1], chunk[2], chunk[3], chunk[4]
                            );
                            apply_entry(&mut dat, &section, index, &line);
                            index += 1;
                        }
                    }
                } else {
                    for value in nums(rest) {
                        apply_entry(&mut dat, &section, index, &value.to_string());
                        index += 1;
                    }
                }
            }
            continue;
        }
        apply_entry(&mut dat, &section, index, line);
        index += 1;
    }
    if dat.accel.is_empty() {
        return Err("train.dat has no #ACCELERATION entries".to_string());
    }
    for curve in &mut dat.accel {
        curve.legacy = legacy_accel;
    }
    if dat.cars.motor_cars == 0 && dat.cars.trailer_cars == 0 {
        dat.cars.motor_cars = 1;
    }
    if dat.cars.front_is_motor && dat.cars.motor_cars == 0 {
        dat.cars.trailer_cars = dat.cars.trailer_cars.max(1);
    }
    if !dat.cars.front_is_motor && dat.cars.trailer_cars == 0 {
        dat.cars.trailer_cars = 1;
    }
    Ok(dat)
}

fn apply_entry(dat: &mut TrainDat, section: &str, index: usize, line: &str) {
    let v = nums(line);
    match section {
        "ACCELERATION" => {
            if v.len() >= 5 {
                dat.accel.push(BveAccelCurve {
                    a0: v[0].max(0.0),
                    a1: v[1].max(0.0),
                    v1: v[2].max(0.01),
                    v2: v[3].max(v[2].max(0.01)),
                    exponent: v[4].max(0.01),
                    legacy: dat.legacy_accel,
                });
            }
        }
        "PERFORMANCE" | "DECELERATION" => match index {
            0 if !v.is_empty() => dat.performance.decel_kmh_s = v[0].max(0.0),
            1 if !v.is_empty() => dat.performance.static_friction = v[0].clamp(0.01, 1.5),
            2 => {}
            3 if !v.is_empty() => dat.performance.rolling_resistance = v[0].max(0.0),
            4 if !v.is_empty() => dat.performance.aero_drag = v[0].max(0.0),
            _ => {}
        },
        "BRAKE" => {
            if index == 0 {
                if let Some(x) = v.first() {
                    dat.brake_type = *x as i32;
                }
            }
        }
        "PRESSURE" => match index {
            0 if !v.is_empty() => dat.pressure.service_kpa = v[0].max(0.0),
            1 if !v.is_empty() => dat.pressure.emergency_kpa = v[0].max(0.0),
            2 if !v.is_empty() => dat.pressure.main_reservoir_min_kpa = v[0].max(0.0),
            3 if !v.is_empty() => dat.pressure.main_reservoir_max_kpa = v[0].max(0.0),
            4 if !v.is_empty() => dat.pressure.brake_pipe_kpa = v[0].max(0.0),
            _ => {}
        },
        "HANDLE" => match index {
            0 if !v.is_empty() => dat.handle.handle_type = v[0] as i32,
            1 if !v.is_empty() => dat.handle.power_notches = v[0].max(0.0).round() as usize,
            2 if !v.is_empty() => dat.handle.brake_notches = v[0].max(0.0).round() as usize,
            _ => {}
        },
        "CAB" | "COCKPIT" => match index {
            0 if !v.is_empty() => {
                dat.cab.x_mm = v[0];
                dat.cab.defined = true;
            }
            1 if !v.is_empty() => dat.cab.y_mm = v[0],
            2 if !v.is_empty() => dat.cab.z_mm = v[0],
            3 if !v.is_empty() => dat.cab.driver_car = v[0].max(0.0).round() as usize,
            _ => {}
        },
        "CAR" => match index {
            0 if !v.is_empty() => dat.cars.motor_mass_t = v[0].max(0.1),
            1 if !v.is_empty() => dat.cars.motor_cars = v[0].max(0.0).round() as usize,
            2 if !v.is_empty() => dat.cars.trailer_mass_t = v[0].max(0.1),
            3 if !v.is_empty() => dat.cars.trailer_cars = v[0].max(0.0).round() as usize,
            4 if !v.is_empty() => dat.cars.length_m = v[0].clamp(2.0, 60.0),
            5 if !v.is_empty() => dat.cars.front_is_motor = v[0] > 0.5,
            6 if !v.is_empty() => dat.cars.width_m = v[0].clamp(1.0, 6.0),
            7 if !v.is_empty() => dat.cars.height_m = v[0].clamp(1.0, 8.0),
            8 if !v.is_empty() => dat.cars.centre_of_mass_height_m = v[0].clamp(0.1, 6.0),
            9 if !v.is_empty() => dat.cars.exposed_frontal_area_m2 = v[0].max(0.0),
            10 if !v.is_empty() => dat.cars.unexposed_frontal_area_m2 = v[0].max(0.0),
            _ => {}
        },
        _ => {}
    }
}

/// Which cars are motor cars. Mirrors the documented simple cases and spreads
/// the rest symmetrically from the chosen end.
pub fn motor_car_mask(motor_cars: usize, trailer_cars: usize, front_is_motor: bool) -> Vec<bool> {
    let total = motor_cars + trailer_cars;
    let mut mask = vec![false; total];
    if total == 0 {
        return vec![true];
    }
    let motors = motor_cars.min(total);
    if front_is_motor {
        let mut left = 0usize;
        let mut right = total.saturating_sub(1);
        let mut placed = 0usize;
        while placed < motors {
            mask[left] = true;
            left += 1;
            placed += 1;
            if placed < motors && right >= left {
                mask[right] = true;
                right = right.saturating_sub(1);
                placed += 1;
            }
        }
    } else {
        // Fill from the rear forwards. This gives the documented one-motor
        // rear-car and two-motor/two-rear-cars layouts.
        for i in 0..motors {
            let idx = total - 1 - i;
            if idx < total {
                mask[idx] = true;
            }
        }
    }
    mask
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_documented_example() {
        let text = include_str!("../../assets/openbve/SampleTrain/train.dat");
        let dat = parse(text).expect("sample train.dat");
        assert_eq!(dat.cab.driver_car, 0);
        assert!(dat.cab.y_mm > 2000.0);
        assert_eq!(dat.accel.len(), 4);
        assert_eq!(dat.cars.motor_cars + dat.cars.trailer_cars, 2);
        let a0 = dat.accel[0].acceleration_kmh_s(0.0);
        assert!((a0 - dat.accel[0].a0).abs() < 1e-5);
        let mid = dat.accel[0].acceleration_kmh_s(dat.accel[0].v1 * 0.5);
        let want = dat.accel[0].a0 + (dat.accel[0].a1 - dat.accel[0].a0) * 0.5;
        assert!((mid - want).abs() < 1e-4);
    }

    #[test]
    fn unknown_identifier_falls_back_to_version_2() {
        let dat = parse("SOMETHING\n#ACCELERATION\n1,1,20,60,1\n#CAR\n30 1 30 0 20 1\n")
            .expect("unknown identifier still parses as version 2.0");
        assert!(!dat.legacy_accel);
        assert!(dat.identifier_warning.is_some());
        assert_eq!(dat.accel.len(), 1);
    }

    #[test]
    fn motor_mask_matches_documented_layouts() {
        assert_eq!(motor_car_mask(1, 0, true), vec![true]);
        assert_eq!(motor_car_mask(1, 2, false), vec![false, false, true]);
        assert_eq!(motor_car_mask(1, 2, true), vec![true, false, false]);
        assert_eq!(motor_car_mask(2, 1, false), vec![false, true, true]);
        assert_eq!(motor_car_mask(2, 1, true), vec![true, false, true]);
    }
}
