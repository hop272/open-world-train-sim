//! Minimal XML reader and `train.xml` normaliser for newer OpenBVE trains.
//! Only the subset needed by train definitions is implemented.

use crate::physics::BveAccelCurve;
use std::path::{Path, PathBuf};

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct XmlNode {
    pub name: String,
    pub text: String,
    pub children: Vec<XmlNode>,
}

impl XmlNode {
    pub fn child(&self, name: &str) -> Option<&XmlNode> {
        self.children
            .iter()
            .find(|c| c.name.eq_ignore_ascii_case(name))
    }

    pub fn children_named<'a>(&'a self, name: &'a str) -> impl Iterator<Item = &'a XmlNode> + 'a {
        self.children
            .iter()
            .filter(move |c| c.name.eq_ignore_ascii_case(name))
    }

    pub fn find(&self, name: &str) -> Option<&XmlNode> {
        if self.name.eq_ignore_ascii_case(name) {
            return Some(self);
        }
        for c in &self.children {
            if let Some(found) = c.find(name) {
                return Some(found);
            }
        }
        None
    }

    pub fn find_all<'a>(&'a self, name: &str, out: &mut Vec<&'a XmlNode>) {
        if self.name.eq_ignore_ascii_case(name) {
            out.push(self);
        }
        for c in &self.children {
            c.find_all(name, out);
        }
    }

    pub fn text_trim(&self) -> &str {
        self.text.trim()
    }

    pub fn number(&self) -> Option<f32> {
        self.text_trim()
            .parse::<f32>()
            .ok()
            .filter(|v| v.is_finite())
    }
}

fn decode_entities(s: &str) -> String {
    s.replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&quot;", "\"")
        .replace("&apos;", "'")
        .replace("&amp;", "&")
}

fn tag_name(inside: &str) -> &str {
    inside
        .split(|c: char| c.is_whitespace() || c == '/')
        .next()
        .unwrap_or("")
}

/// Parse an XML document into a tree. Comments and processing instructions
/// are skipped; text is trimmed and entities are decoded.
pub fn parse_document(src: &str) -> Result<XmlNode, String> {
    let mut src = src.strip_prefix('\u{feff}').unwrap_or(src).to_string();
    // Remove comments and CDATA wrappers before scanning tags.
    while let Some(a) = src.find("<!--") {
        let Some(b) = src[a + 4..].find("-->") else {
            return Err("unterminated XML comment".to_string());
        };
        src.replace_range(a..a + 4 + b + 3, "");
    }
    let bytes = src.as_bytes();
    let mut i = 0usize;
    let mut stack: Vec<XmlNode> = Vec::new();
    let mut root: Option<XmlNode> = None;
    while i < bytes.len() {
        let Some(lt) = src[i..].find('<') else {
            let text = decode_entities(&src[i..]);
            if let Some(top) = stack.last_mut() {
                top.text.push_str(text.trim());
            }
            break;
        };
        let text = &src[i..i + lt];
        if !text.trim().is_empty() {
            if let Some(top) = stack.last_mut() {
                if !top.text.is_empty() {
                    top.text.push(' ');
                }
                top.text.push_str(&decode_entities(text.trim()));
            }
        }
        let start = i + lt;
        let Some(gt_rel) = src[start..].find('>') else {
            return Err("unterminated XML tag".to_string());
        };
        let end = start + gt_rel;
        let inside = src[start + 1..end].trim();
        i = end + 1;
        if inside.starts_with('?') || inside.starts_with('!') {
            continue;
        }
        if let Some(close) = inside.strip_prefix('/') {
            let name = tag_name(close);
            let Some(node) = stack.pop() else {
                return Err(format!("unexpected closing tag </{name}>"));
            };
            if !node.name.eq_ignore_ascii_case(name) {
                return Err(format!(
                    "mismatched closing tag </{name}> for <{}>",
                    node.name
                ));
            }
            if let Some(parent) = stack.last_mut() {
                parent.children.push(node);
            } else {
                root = Some(node);
            }
            continue;
        }
        let self_closing = inside.ends_with('/');
        let content = if self_closing {
            inside[..inside.len() - 1].trim()
        } else {
            inside
        };
        let name = tag_name(content).to_string();
        if name.is_empty() {
            continue;
        }
        let node = XmlNode {
            name,
            text: String::new(),
            children: Vec::new(),
        };
        if self_closing {
            if let Some(parent) = stack.last_mut() {
                parent.children.push(node);
            } else {
                root = Some(node);
            }
        } else {
            stack.push(node);
        }
    }
    if let Some(node) = stack.pop() {
        if stack.is_empty() && root.is_none() {
            root = Some(node);
        } else {
            return Err(format!("unclosed XML tag <{}>", node.name));
        }
    }
    root.ok_or_else(|| "XML document has no root element".to_string())
}

/// Read a text file, stripping a UTF-8 BOM and replacing bad bytes.
pub fn read_text(path: &Path) -> Result<String, String> {
    let bytes = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    let bytes = bytes.strip_prefix(&[0xEF, 0xBB, 0xBF]).unwrap_or(&bytes);
    let text = String::from_utf8_lossy(bytes).into_owned();
    // UTF-16LE BOM support (rare but valid in OpenBVE content).
    if bytes.len() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE {
        let units: Vec<u16> = bytes[2..]
            .chunks_exact(2)
            .map(|c| u16::from_le_bytes([c[0], c[1]]))
            .collect();
        return Ok(String::from_utf16_lossy(&units));
    }
    Ok(text)
}

#[derive(Debug, Clone)]
pub struct XmlBogie {
    pub object: Option<String>,
    pub rear_axle_m: f32,
    pub front_axle_m: f32,
    pub reversed: bool,
}

#[derive(Debug, Clone, Default)]
pub struct XmlCar {
    pub length_m: Option<f32>,
    pub width_m: Option<f32>,
    pub height_m: Option<f32>,
    pub mass_kg: Option<f32>,
    pub motor: Option<bool>,
    pub object: Option<String>,
    pub reversed: bool,
    pub car_axles: Option<(f32, f32)>,
    pub front_bogie: Option<XmlBogie>,
    pub rear_bogie: Option<XmlBogie>,
    pub curves: Vec<BveAccelCurve>,
    pub brake_decel_kmh_s: Option<f32>,
    pub interior_view: Option<String>,
    pub driver_position: Option<[f32; 3]>,
    pub frontal_area_m2: Option<f32>,
}

#[derive(Debug, Clone, Default)]
pub struct XmlTrain {
    pub name: Option<String>,
    pub description: Option<String>,
    pub cars: Vec<XmlCar>,
    pub driver_car: usize,
    pub service_pressure_kpa: Option<f32>,
    pub emergency_pressure_kpa: Option<f32>,
    pub brake_pipe_kpa: Option<f32>,
    pub static_friction: Option<f32>,
    pub rolling_resistance: Option<f32>,
    pub aero_drag: Option<f32>,
    pub warnings: Vec<String>,
}

fn f32_child(node: &XmlNode, names: &[&str]) -> Option<f32> {
    for name in names {
        if let Some(c) = node.find(name) {
            if let Some(v) = c.number() {
                return Some(v);
            }
        }
    }
    None
}

fn bool_child(node: &XmlNode, name: &str) -> Option<bool> {
    node.find(name).map(|c| {
        matches!(
            c.text_trim().to_ascii_lowercase().as_str(),
            "true" | "1" | "yes"
        )
    })
}

fn path_child(node: &XmlNode, name: &str) -> Option<String> {
    node.find(name)
        .map(|c| c.text_trim().trim_matches('"').replace('\\', "/"))
        .filter(|s| !s.is_empty() && !s.eq_ignore_ascii_case("none"))
}

fn parse_bogie(node: &XmlNode) -> XmlBogie {
    let rear = f32_child(node, &["RearAxle", "RearAxlePosition"]).unwrap_or(-1.0);
    let front = f32_child(node, &["FrontAxle", "FrontAxlePosition"]).unwrap_or(1.0);
    XmlBogie {
        object: path_child(node, "Object"),
        rear_axle_m: rear,
        front_axle_m: front.max(rear + 0.1),
        reversed: bool_child(node, "IsReversed")
            .or_else(|| bool_child(node, "Reversed"))
            .unwrap_or(false),
    }
}

fn push_unique_node<'a>(nodes: &mut Vec<&'a XmlNode>, node: &'a XmlNode) {
    if !nodes.iter().any(|n| std::ptr::eq(*n, node)) {
        nodes.push(node);
    }
}

fn parse_curves(car: &XmlNode) -> Vec<BveAccelCurve> {
    let mut containers = Vec::new();
    car.find_all("AccelerationCurves", &mut containers);
    let mut nodes: Vec<&XmlNode> = Vec::new();
    for container in &containers {
        // The documented curve node is <OpenBVE>; older files use <Curve> or
        // put the stage tags directly in <AccelerationCurves>.
        let mut openbve_nodes = Vec::new();
        container.find_all("OpenBVE", &mut openbve_nodes);
        for n in openbve_nodes {
            push_unique_node(&mut nodes, n);
        }
        let mut curve_nodes = Vec::new();
        container.find_all("Curve", &mut curve_nodes);
        for n in curve_nodes {
            push_unique_node(&mut nodes, n);
        }
        for child in &container.children {
            if child.find("StageZeroAcceleration").is_some() {
                push_unique_node(&mut nodes, child);
            }
        }
    }
    if nodes.is_empty() {
        let mut curve_nodes = Vec::new();
        car.find_all("Curve", &mut curve_nodes);
        for n in curve_nodes {
            push_unique_node(&mut nodes, n);
        }
    }
    let mut curves = Vec::new();
    for n in nodes {
        let Some(a0) = f32_child(n, &["StageZeroAcceleration", "Acceleration"]) else {
            continue;
        };
        let a1 = f32_child(n, &["StageOneAcceleration"]).unwrap_or(a0);
        let v1 = f32_child(n, &["StageOneSpeed"]).unwrap_or(1.0);
        let v2 = f32_child(n, &["StageTwoSpeed"]).unwrap_or(v1);
        let e = f32_child(n, &["StageTwoExponent"]).unwrap_or(1.0);
        // train.xml curves use the same units as train.dat: km/h/s and km/h.
        curves.push(BveAccelCurve {
            a0: a0.max(0.0),
            a1: a1.max(0.0),
            v1: v1.max(0.01),
            v2: v2.max(0.02),
            exponent: e.max(0.01),
            legacy: false,
        });
    }
    curves
}

fn parse_car_node(node: &XmlNode, folder: &Path, depth: usize) -> Vec<XmlCar> {
    let text = node.text_trim();
    if node.children.is_empty() && !text.is_empty() {
        // <Car>file.xml</Car>: read the child car file.
        if depth > 2 {
            return Vec::new();
        }
        let rel = text.trim_matches('"').replace('\\', "/");
        let path = resolve_path(folder, &rel);
        let Some(path) = path else {
            return Vec::new();
        };
        let Ok(text) = read_text(&path) else {
            return Vec::new();
        };
        let Ok(root) = parse_document(&text) else {
            return Vec::new();
        };
        let child_folder = path.parent().unwrap_or(folder).to_path_buf();
        let mut out = Vec::new();
        if root.name.eq_ignore_ascii_case("Car") {
            out.push(parse_inline_car(&root));
        } else {
            let mut car_nodes = Vec::new();
            root.find_all("Car", &mut car_nodes);
            for c in car_nodes {
                let mut parsed = parse_car_node(c, &child_folder, depth + 1);
                out.append(&mut parsed);
            }
        }
        return out;
    }
    vec![parse_inline_car(node)]
}

fn parse_inline_car(node: &XmlNode) -> XmlCar {
    let mass_kg = f32_child(node, &["Mass"]).map(|m| if m < 500.0 { m * 1000.0 } else { m });
    let front_bogie = node
        .child("FrontBogie")
        .map(parse_bogie)
        .or_else(|| node.find("FrontBogie").map(parse_bogie));
    let rear_bogie = node
        .child("RearBogie")
        .map(parse_bogie)
        .or_else(|| node.find("RearBogie").map(parse_bogie));
    let car_axles = match (
        f32_child(node, &["RearAxle"]),
        f32_child(node, &["FrontAxle"]),
    ) {
        (Some(r), Some(f)) => Some((r, f)),
        _ => None,
    };
    let curves = parse_curves(node);
    let motor = bool_child(node, "MotorCar")
        .or_else(|| bool_child(node, "IsMotorCar"))
        .or_else(|| node.find("Power").map(|_| !curves.is_empty()))
        .or_else(|| (!curves.is_empty()).then_some(true));
    let brake_decel = f32_child(
        node,
        &["Deceleration", "ServiceDeceleration", "BrakeDeceleration"],
    )
    .or_else(|| {
        node.find("Brake")
            .and_then(|b| f32_child(b, &["Deceleration", "ServiceDeceleration"]))
    })
    .or_else(|| {
        node.find("Performance")
            .and_then(|p| f32_child(p, &["Deceleration"]))
    });
    XmlCar {
        length_m: f32_child(node, &["Length"]),
        width_m: f32_child(node, &["Width"]),
        height_m: f32_child(node, &["Height"]),
        mass_kg,
        motor,
        object: path_child(node, "Object").or_else(|| path_child(node, "ExteriorObject")),
        reversed: bool_child(node, "Reversed")
            .or_else(|| bool_child(node, "IsReversed"))
            .unwrap_or(false),
        car_axles,
        front_bogie,
        rear_bogie,
        curves,
        brake_decel_kmh_s: brake_decel,
        interior_view: path_child(node, "InteriorView"),
        driver_position: node.find("DriverPosition").and_then(|n| {
            let v: Vec<f32> = n
                .text_trim()
                .split(|c: char| c == ',' || c.is_whitespace())
                .filter_map(|s| s.parse::<f32>().ok())
                .collect();
            (v.len() >= 3).then_some([v[0], v[1], v[2]])
        }),
        frontal_area_m2: f32_child(node, &["ExposedFrontalArea", "FrontalArea"]),
    }
}

fn pressure_kpa(v: f32) -> f32 {
    if v > 10_000.0 { v / 1000.0 } else { v }
}

fn resolve_path(folder: &Path, rel: &str) -> Option<PathBuf> {
    let rel = rel.replace('\\', "/");
    let direct = folder.join(&rel);
    if direct.is_file() {
        return Some(direct);
    }
    // Case-insensitive segment search.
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

/// Parse a `train.xml` document or child-car path.
pub fn parse_train_xml(text: &str, folder: &Path) -> Result<XmlTrain, String> {
    let root = parse_document(text)?;
    let train_node = if root.name.eq_ignore_ascii_case("Train") {
        root
    } else if let Some(t) = root.find("Train") {
        t.clone()
    } else {
        return Err("train.xml has no <Train> element".to_string());
    };
    let mut out = XmlTrain {
        name: train_node
            .child("Name")
            .or_else(|| train_node.child("Title"))
            .map(|n| n.text_trim().to_string())
            .filter(|s| !s.is_empty()),
        description: train_node
            .child("Description")
            .map(|n| n.text_trim().to_string())
            .filter(|s| !s.is_empty()),
        driver_car: train_node
            .child("DriverCar")
            .and_then(|n| n.number())
            .map(|v| v.max(0.0).round() as usize)
            .unwrap_or(0),
        ..Default::default()
    };
    let pressure_in = |names: &[&str], parents: &[&str]| -> Option<f32> {
        for parent in parents {
            if let Some(p) = train_node.find(parent) {
                if let Some(v) = f32_child(p, names) {
                    return Some(pressure_kpa(v));
                }
            }
        }
        f32_child(&train_node, names).map(pressure_kpa)
    };
    out.service_pressure_kpa = pressure_in(
        &[
            "BrakeCylinderServiceMaximumPressure",
            "ServiceMaximumPressure",
        ],
        &["BrakeCylinder"],
    );
    out.emergency_pressure_kpa = pressure_in(
        &[
            "BrakeCylinderEmergencyMaximumPressure",
            "EmergencyMaximumPressure",
        ],
        &["BrakeCylinder"],
    );
    out.brake_pipe_kpa = pressure_in(
        &["BrakePipeNormalPressure", "NormalPressure"],
        &["BrakePipe"],
    );
    out.static_friction = train_node
        .find("CoefficientOfStaticFriction")
        .and_then(|n| n.number())
        .map(|v| v.clamp(0.01, 1.5));
    out.rolling_resistance = train_node
        .find("CoefficientOfRollingResistance")
        .and_then(|n| n.number())
        .map(|v| v.max(0.0));
    out.aero_drag = train_node
        .find("AerodynamicDragCoefficient")
        .and_then(|n| n.number())
        .map(|v| v.max(0.0));

    let mut car_nodes = Vec::new();
    for child in &train_node.children {
        if child.name.eq_ignore_ascii_case("Car") {
            car_nodes.push(child);
        } else if child.name.eq_ignore_ascii_case("Cars") {
            for c in child.children_named("Car") {
                car_nodes.push(c);
            }
        }
    }
    if car_nodes.is_empty() {
        // Some files nest <Car> in a section or use <CarIndex>.
        let mut all = Vec::new();
        train_node.find_all("Car", &mut all);
        car_nodes = all;
    }
    for node in car_nodes {
        out.cars.extend(parse_car_node(node, folder, 0));
    }
    if out.cars.is_empty() {
        return Err("train.xml has no car definitions".to_string());
    }
    // Collect shared cab data from the driver car if present.
    if out.driver_car >= out.cars.len() {
        out.warnings.push(format!(
            "DriverCar {} is beyond the {} cars; using car 0",
            out.driver_car,
            out.cars.len()
        ));
        out.driver_car = 0;
    }
    if out.cars.iter().all(|c| c.mass_kg.is_none()) {
        out.warnings
            .push("train.xml has no car mass values; using 40 t per car".to_string());
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn xml_tree_and_entities_work() {
        let root = parse_document(
            "<?xml version=\"1.0\"?><Train><Description>A &amp; B</Description><Car><Length>20</Length></Car></Train>",
        )
        .unwrap();
        assert_eq!(root.name, "Train");
        assert_eq!(root.child("Description").unwrap().text_trim(), "A & B");
        assert_eq!(
            root.find("Car")
                .and_then(|c| c.find("Length"))
                .and_then(|n| n.number()),
            Some(20.0)
        );
    }

    #[test]
    fn parses_train_xml_car_and_curves() {
        let xml = "\
<Train>
  <Name>XML Test</Name>
  <Description>Inline</Description>
  <DriverCar>0</DriverCar>
  <Car>
    <Length>22</Length>
    <Mass>42000</Mass>
    <MotorCar>true</MotorCar>
    <Object>Body\\car.b3d</Object>
    <RearAxle>-7</RearAxle>
    <FrontAxle>7</FrontAxle>
    <FrontBogie><Object>Bogie\\b.b3d</Object><RearAxle>-1.2</RearAxle><FrontAxle>1.2</FrontAxle></FrontBogie>
    <RearBogie><Object>Bogie\\b.b3d</Object><RearAxle>-1.2</RearAxle><FrontAxle>1.2</FrontAxle></RearBogie>
    <Power><AccelerationCurves><OpenBVE>
      <StageZeroAcceleration>1.0</StageZeroAcceleration>
      <StageOneAcceleration>0.6</StageOneAcceleration>
      <StageOneSpeed>10</StageOneSpeed>
      <StageTwoSpeed>25</StageTwoSpeed>
      <StageTwoExponent>1.2</StageTwoExponent>
    </OpenBVE></AccelerationCurves></Power>
    <Brake><Deceleration>3.5</Deceleration></Brake>
    <InteriorView>Cab\\cab.b3d</InteriorView>
    <DriverPosition>-0.8, 2.6, 8.5</DriverPosition>
  </Car>
  <Brake><BrakeCylinder><ServiceMaximumPressure>480000</ServiceMaximumPressure></BrakeCylinder></Brake>
</Train>";
        let t = parse_train_xml(xml, Path::new(".")).unwrap();
        assert_eq!(t.name.as_deref(), Some("XML Test"));
        assert_eq!(t.cars.len(), 1);
        let c = &t.cars[0];
        assert_eq!(c.mass_kg, Some(42000.0));
        assert_eq!(c.motor, Some(true));
        assert_eq!(c.object.as_deref(), Some("Body/car.b3d"));
        assert_eq!(c.car_axles, Some((-7.0, 7.0)));
        assert!(c.front_bogie.is_some());
        assert_eq!(c.curves.len(), 1);
        assert!((c.curves[0].a0 - 1.0).abs() < 1e-4);
        assert!((c.curves[0].v1 - 10.0).abs() < 1e-3);
        assert_eq!(c.brake_decel_kmh_s, Some(3.5));
        assert_eq!(c.interior_view.as_deref(), Some("Cab/cab.b3d"));
        assert_eq!(t.service_pressure_kpa, Some(480.0));
    }
}
