//! Parser for OpenBVE `extensions.cfg` (car, bogie and exterior objects).

use std::collections::BTreeMap;

#[derive(Debug, Clone, Default)]
pub struct ExtCar {
    pub object: Option<String>,
    pub length_m: Option<f32>,
    pub axles: Option<(f32, f32)>,
    pub reversed: bool,
}

#[derive(Debug, Clone, Default)]
pub struct ExtBogie {
    pub object: Option<String>,
    pub axles: Option<(f32, f32)>,
    pub reversed: bool,
}

#[derive(Debug, Clone, Default)]
pub struct Extensions {
    pub cars: BTreeMap<usize, ExtCar>,
    pub bogies: BTreeMap<usize, ExtBogie>,
    pub exterior: BTreeMap<usize, String>,
}

fn clean_path(s: &str) -> Option<String> {
    let t = s.trim().trim_matches('"').replace('\\', "/");
    if t.is_empty() || t.eq_ignore_ascii_case("none") {
        None
    } else {
        Some(t)
    }
}

fn parse_bool(s: &str) -> bool {
    matches!(s.trim().to_ascii_lowercase().as_str(), "true" | "1" | "yes")
}

fn parse_pair(s: &str) -> Option<(f32, f32)> {
    let v: Vec<f32> = s
        .split(|c: char| c == ',' || c.is_whitespace())
        .filter(|x| !x.is_empty())
        .filter_map(|x| x.parse::<f32>().ok())
        .filter(|x| x.is_finite())
        .collect();
    if v.len() >= 2 {
        Some((v[0], v[1]))
    } else if v.len() == 1 {
        Some((-v[0].abs(), v[0].abs()))
    } else {
        None
    }
}

fn section_index(name: &str, prefix: &str) -> Option<usize> {
    let rest = name.trim().strip_prefix(prefix)?.trim();
    rest.parse::<usize>().ok()
}

fn key_value(line: &str) -> (&str, &str) {
    if let Some((k, v)) = line.split_once('=') {
        return (k.trim(), v.trim());
    }
    let mut it = line.splitn(2, char::is_whitespace);
    (
        it.next().unwrap_or("").trim(),
        it.next().unwrap_or("").trim(),
    )
}

/// Parse an `extensions.cfg` text. Comments start with `;`.
pub fn parse(text: &str) -> Extensions {
    let text = text.strip_prefix('\u{feff}').unwrap_or(text);
    let mut ext = Extensions::default();
    enum Sec {
        None,
        Car(usize),
        Bogie(usize),
        Exterior(usize),
    }
    let mut sec = Sec::None;
    for raw in text.lines() {
        let line = raw.split(';').next().unwrap_or("").trim();
        if line.is_empty() {
            continue;
        }
        if line.starts_with('[') && line.ends_with(']') {
            let inner = line[1..line.len() - 1].trim();
            let lower = inner.to_ascii_lowercase();
            if let Some(i) = section_index(&lower, "car") {
                sec = Sec::Car(i);
            } else if let Some(i) = section_index(&lower, "bogie") {
                sec = Sec::Bogie(i);
            } else if lower.starts_with("exterior") {
                let i = lower
                    .strip_prefix("exterior")
                    .map(str::trim)
                    .and_then(|s| s.parse::<usize>().ok())
                    .unwrap_or(0);
                sec = Sec::Exterior(i);
            } else {
                sec = Sec::None;
            }
            continue;
        }
        match &sec {
            Sec::Car(i) => {
                let car = ext.cars.entry(*i).or_default();
                let (key, val) = key_value(line);
                match key.to_ascii_lowercase().as_str() {
                    "object" => car.object = clean_path(val),
                    "length" => {
                        car.length_m = val
                            .split(',')
                            .next()
                            .and_then(|s| s.trim().parse::<f32>().ok())
                    }
                    "axles" => car.axles = parse_pair(val),
                    "reversed" => car.reversed = parse_bool(val),
                    _ => {}
                }
            }
            Sec::Bogie(i) => {
                let bogie = ext.bogies.entry(*i).or_default();
                let (key, val) = key_value(line);
                match key.to_ascii_lowercase().as_str() {
                    "object" => bogie.object = clean_path(val),
                    "axles" => bogie.axles = parse_pair(val),
                    "reversed" => bogie.reversed = parse_bool(val),
                    _ => {}
                }
            }
            Sec::Exterior(i) => {
                let (key, val) = key_value(line);
                let value = if key.is_empty() { line } else { val };
                if let Some(p) = clean_path(value) {
                    ext.exterior.insert(*i, p);
                }
            }
            Sec::None => {}
        }
    }
    ext
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_sample_extensions() {
        let text = include_str!("../../assets/openbve/SampleTrain/extensions.cfg");
        let ext = parse(text);
        assert_eq!(ext.cars.len(), 2);
        assert_eq!(ext.bogies.len(), 4);
        assert_eq!(ext.cars[&0].object.as_deref(), Some("Body/emu_body.b3d"));
        assert_eq!(ext.cars[&0].axles, Some((-6.0, 6.0)));
        assert_eq!(ext.bogies[&0].object.as_deref(), Some("Bogie/bogie.b3d"));
        assert_eq!(ext.bogies[&0].axles, Some((-1.25, 1.25)));
        assert!(!ext.cars[&0].reversed);
    }
}
