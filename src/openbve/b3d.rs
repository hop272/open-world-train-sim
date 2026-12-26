//! Parser for OpenBVE `.b3d` native object files.
//!
//! Written from the public format documentation. B3D coordinates already use
//! the sim's vehicle frame (+X right, +Y up, +Z forward, origin at the car or
//! bogie centre on the rail top), so vertices are kept as authored.

use bevy::math::Vec3;
use std::collections::HashMap;

#[derive(Debug, Clone, PartialEq, Eq, Hash)]
struct MaterialKey {
    texture: Option<String>,
    color: [u8; 4],
    emissive: [u8; 3],
    additive: bool,
    transparent: Option<[u8; 3]>,
}

#[derive(Debug, Clone, Default, PartialEq, Eq)]
struct FaceMaterial {
    color: [u8; 4],
    emissive: [u8; 3],
    transparent: Option<[u8; 3]>,
}

impl FaceMaterial {
    fn new() -> Self {
        Self {
            color: [255, 255, 255, 255],
            emissive: [0, 0, 0],
            transparent: None,
        }
    }
}

#[derive(Debug, Clone)]
struct Vertex {
    pos: [f32; 3],
    normal: [f32; 3],
    uv: [f32; 2],
}

#[derive(Debug, Clone)]
struct Face {
    indices: Vec<usize>,
    material: FaceMaterial,
}

#[derive(Debug, Clone)]
struct Section {
    texture: Option<String>,
    additive: bool,
    /// Material state applied to faces created after a Color/EmissiveColor/
    /// Transparent command. The commands also update faces already created
    /// in this section, as documented.
    current: FaceMaterial,
    verts: Vec<Vertex>,
    faces: Vec<Face>,
}

impl Default for Section {
    fn default() -> Self {
        Self {
            texture: None,
            additive: false,
            current: FaceMaterial::new(),
            verts: Vec::new(),
            faces: Vec::new(),
        }
    }
}

/// One material group ready to build a Bevy mesh.
#[derive(Debug, Clone)]
pub struct B3dPart {
    pub texture: Option<String>,
    pub color: [u8; 4],
    pub emissive: [u8; 3],
    pub additive: bool,
    pub transparent: Option<[u8; 3]>,
    pub positions: Vec<[f32; 3]>,
    pub normals: Vec<[f32; 3]>,
    pub uvs: Vec<[f32; 2]>,
    pub indices: Vec<u32>,
}

#[derive(Debug, Clone, Default)]
pub struct B3dModel {
    pub parts: Vec<B3dPart>,
    pub vertex_count: usize,
    pub face_count: usize,
    pub section_count: usize,
    pub textures: Vec<String>,
    pub warnings: Vec<String>,
}

fn args(line: &str) -> Vec<&str> {
    line.split(|c: char| c == ',' || c.is_whitespace())
        .filter(|s| !s.is_empty())
        .collect()
}

fn parse_f32(s: &str, default: f32) -> f32 {
    s.trim()
        .parse::<f32>()
        .ok()
        .filter(|v| v.is_finite())
        .unwrap_or(default)
}

fn parse_color(a: &[&str], default_alpha: u8) -> Option<[u8; 4]> {
    if a.is_empty() {
        return None;
    }
    let c = |i: usize, d: u8| -> u8 {
        a.get(i)
            .and_then(|s| s.parse::<f32>().ok())
            .map(|v| v.clamp(0.0, 255.0).round() as u8)
            .unwrap_or(d)
    };
    Some([c(0, 255), c(1, 255), c(2, 255), c(3, default_alpha)])
}

fn transform_vertices(
    verts: &mut [Vertex],
    f: impl Fn([f32; 3], [f32; 3]) -> ([f32; 3], [f32; 3]),
) {
    for v in verts {
        let (p, n) = f(v.pos, v.normal);
        v.pos = p;
        v.normal = n;
    }
}

fn rotate_axis(p: [f32; 3], axis: [f32; 3], angle: f32) -> [f32; 3] {
    let len = (axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]).sqrt();
    if len < 1e-6 {
        return rotate_axis(p, [1.0, 0.0, 0.0], angle);
    }
    let k = [axis[0] / len, axis[1] / len, axis[2] / len];
    let (s, c) = angle.sin_cos();
    let dot = k[0] * p[0] + k[1] * p[1] + k[2] * p[2];
    let cross = [
        k[1] * p[2] - k[2] * p[1],
        k[2] * p[0] - k[0] * p[2],
        k[0] * p[1] - k[1] * p[0],
    ];
    [
        p[0] * c + cross[0] * s + k[0] * dot * (1.0 - c),
        p[1] * c + cross[1] * s + k[1] * dot * (1.0 - c),
        p[2] * c + cross[2] * s + k[2] * dot * (1.0 - c),
    ]
}

fn push_face(section: &mut Section, indices: Vec<usize>) {
    section.faces.push(Face {
        indices,
        material: section.current.clone(),
    });
}

fn cube(section: &mut Section, half: [f32; 3]) {
    let [x, y, z] = half;
    let base = section.verts.len();
    let points = [
        [x, y, -z],
        [x, -y, -z],
        [-x, -y, -z],
        [-x, y, -z],
        [x, y, z],
        [x, -y, z],
        [-x, -y, z],
        [-x, y, z],
    ];
    for p in points {
        section.verts.push(Vertex {
            pos: p,
            normal: [0.0; 3],
            uv: [0.0, 0.0],
        });
    }
    // Winding and face table from the documented Cube expansion.
    let faces = [
        [0, 1, 2, 3],
        [0, 4, 5, 1],
        [0, 3, 7, 4],
        [6, 5, 4, 7],
        [6, 7, 3, 2],
        [6, 2, 1, 5],
    ];
    for f in faces {
        push_face(section, f.iter().map(|i| base + i).collect());
    }
}

fn cylinder(section: &mut Section, n: usize, upper_r: f32, lower_r: f32, height: f32) {
    let n = n.clamp(3, 64);
    let base = section.verts.len();
    let upper_cap = upper_r >= 0.0;
    let lower_cap = lower_r >= 0.0;
    let upper_r = upper_r.abs();
    let lower_r = lower_r.abs();
    let half = height * 0.5;
    let slope = (upper_r - lower_r) / height.abs().max(1e-4);
    let nrm_len = (1.0 + slope * slope).sqrt();
    for ring in 0..=2 {
        let (y, r) = if ring <= 1 {
            (half, upper_r)
        } else {
            (-half, lower_r)
        };
        for i in 0..=n {
            let t = i as f32 / n as f32;
            let a = t * std::f32::consts::TAU;
            let (s, c) = a.sin_cos();
            if ring <= 1 {
                // Store the shared rim vertices once; ring 1 reuses them.
                if ring == 0 {
                    section.verts.push(Vertex {
                        pos: [r * c, y, r * s],
                        normal: [c / nrm_len, -slope / nrm_len, s / nrm_len],
                        uv: [t, 0.0],
                    });
                }
            } else {
                section.verts.push(Vertex {
                    pos: [r * c, y, r * s],
                    normal: [c / nrm_len, -slope / nrm_len, s / nrm_len],
                    uv: [t, 1.0],
                });
            }
        }
    }
    for i in 0..n {
        let top0 = base + i;
        let top1 = base + i + 1;
        let bot0 = base + (n + 1) + i;
        let bot1 = base + (n + 1) + i + 1;
        push_face(section, vec![top0, top1, bot1, bot0]);
    }
    // Caps are single convex n-gon faces, as documented (n+2 faces total).
    if upper_cap && upper_r > 1e-5 {
        let mut ring: Vec<usize> = (0..n).map(|i| base + i).collect();
        ring.reverse();
        push_face(section, ring);
    }
    if lower_cap && lower_r > 1e-5 {
        let ring: Vec<usize> = (0..n).map(|i| base + (n + 1) + i).collect();
        push_face(section, ring);
    }
}

fn apply_color_to_existing(section: &mut Section, f: impl Fn(&mut FaceMaterial)) {
    for face in &mut section.faces {
        f(&mut face.material);
    }
}

fn apply_to_all_sections(sections: &mut [Section], f: impl Fn(&mut FaceMaterial) + Copy) {
    for sec in sections {
        f(&mut sec.current);
        for face in &mut sec.faces {
            f(&mut face.material);
        }
    }
}

/// Parse B3D text into material-grouped triangle meshes.
pub fn parse(text: &str) -> B3dModel {
    let mut sections: Vec<Section> = Vec::new();
    let mut warnings: Vec<String> = Vec::new();
    for raw in text.lines() {
        let line = raw.split(';').next().unwrap_or("").trim();
        if line.is_empty() {
            continue;
        }
        if line.eq_ignore_ascii_case("[MeshBuilder]") {
            sections.push(Section::default());
            continue;
        }
        let (cmd, rest) = match line.find(|c: char| c.is_whitespace() || c == ',') {
            Some(pos) => (&line[..pos], line[pos..].trim()),
            None => (line, ""),
        };
        let lower = cmd.to_ascii_lowercase();
        let a = args(rest);
        if sections.is_empty() {
            if !lower.is_empty() {
                warnings.push(format!("command {cmd} before [MeshBuilder] ignored"));
            }
            continue;
        }
        // "All" transforms apply to every section, including the current one.
        if lower.starts_with("translateall") {
            let v = [
                parse_f32(a.first().copied().unwrap_or(""), 0.0),
                parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                parse_f32(a.get(2).copied().unwrap_or(""), 0.0),
            ];
            for sec in &mut sections {
                transform_vertices(&mut sec.verts, |p, n| {
                    ([p[0] + v[0], p[1] + v[1], p[2] + v[2]], n)
                });
            }
            continue;
        }
        if lower.starts_with("scaleall") {
            let v = [
                parse_f32(a.first().copied().unwrap_or(""), 1.0),
                parse_f32(a.get(1).copied().unwrap_or(""), 1.0),
                parse_f32(a.get(2).copied().unwrap_or(""), 1.0),
            ];
            for sec in &mut sections {
                transform_vertices(&mut sec.verts, |p, n| {
                    (
                        [p[0] * v[0], p[1] * v[1], p[2] * v[2]],
                        [
                            n[0] / v[0].abs().max(1e-5),
                            n[1] / v[1].abs().max(1e-5),
                            n[2] / v[2].abs().max(1e-5),
                        ],
                    )
                });
            }
            continue;
        }
        if lower.starts_with("rotateall") {
            let axis = [
                parse_f32(a.first().copied().unwrap_or(""), 0.0),
                parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                parse_f32(a.get(2).copied().unwrap_or(""), 1.0),
            ];
            let angle = parse_f32(a.get(3).copied().unwrap_or(""), 0.0).to_radians();
            for sec in &mut sections {
                transform_vertices(&mut sec.verts, |p, n| {
                    (rotate_axis(p, axis, angle), rotate_axis(n, axis, angle))
                });
            }
            continue;
        }
        if lower.starts_with("mirrorall") {
            let flags = [
                parse_f32(a.first().copied().unwrap_or(""), 0.0) != 0.0,
                parse_f32(a.get(1).copied().unwrap_or(""), 0.0) != 0.0,
                parse_f32(a.get(2).copied().unwrap_or(""), 0.0) != 0.0,
            ];
            for sec in &mut sections {
                transform_vertices(&mut sec.verts, |p, n| {
                    let mut q = p;
                    let mut m = n;
                    for i in 0..3 {
                        if flags[i] {
                            q[i] = -q[i];
                            m[i] = -m[i];
                        }
                    }
                    (q, m)
                });
            }
            continue;
        }
        if lower == "colorall" || lower == "setcolorall" {
            if let Some(c) = parse_color(&a, 255) {
                apply_to_all_sections(&mut sections, move |m| m.color = c);
            }
            continue;
        }
        if lower == "emissivecolorall" || lower == "setemissivecolorall" {
            if let Some(c) = parse_color(&a, 255) {
                let e = [c[0], c[1], c[2]];
                apply_to_all_sections(&mut sections, move |m| m.emissive = e);
            }
            continue;
        }
        if lower == "shearall" {
            let d = [
                parse_f32(a.first().copied().unwrap_or(""), 0.0),
                parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                parse_f32(a.get(2).copied().unwrap_or(""), 0.0),
            ];
            let s = [
                parse_f32(a.get(3).copied().unwrap_or(""), 0.0),
                parse_f32(a.get(4).copied().unwrap_or(""), 0.0),
                parse_f32(a.get(5).copied().unwrap_or(""), 0.0),
            ];
            let ratio = parse_f32(a.get(6).copied().unwrap_or(""), 0.0);
            for sec in &mut sections {
                transform_vertices(&mut sec.verts, |p, n| {
                    let dlen = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]).sqrt().max(1e-6);
                    let slen = (s[0] * s[0] + s[1] * s[1] + s[2] * s[2]).sqrt().max(1e-6);
                    let dn = [d[0] / dlen, d[1] / dlen, d[2] / dlen];
                    let sn = [s[0] / slen, s[1] / slen, s[2] / slen];
                    let dot = p[0] * sn[0] + p[1] * sn[1] + p[2] * sn[2];
                    (
                        [
                            p[0] + dn[0] * ratio * dot,
                            p[1] + dn[1] * ratio * dot,
                            p[2] + dn[2] * ratio * dot,
                        ],
                        n,
                    )
                });
            }
            continue;
        }
        let section = sections.last_mut().expect("section exists");
        match lower.as_str() {
            "vertex" => {
                let p = [
                    parse_f32(a.first().copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(2).copied().unwrap_or(""), 0.0),
                ];
                let n = [
                    parse_f32(a.get(3).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(4).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(5).copied().unwrap_or(""), 0.0),
                ];
                section.verts.push(Vertex {
                    pos: p,
                    normal: n,
                    uv: [0.0, 0.0],
                });
            }
            "cube" => cube(
                section,
                [
                    parse_f32(a.first().copied().unwrap_or(""), 0.5),
                    parse_f32(a.get(1).copied().unwrap_or(""), 0.5),
                    parse_f32(a.get(2).copied().unwrap_or(""), 0.5),
                ],
            ),
            "cylinder" => cylinder(
                section,
                a.first()
                    .and_then(|s| s.parse::<usize>().ok())
                    .unwrap_or(12),
                parse_f32(a.get(1).copied().unwrap_or(""), 0.5),
                parse_f32(a.get(2).copied().unwrap_or(""), 0.5),
                parse_f32(a.get(3).copied().unwrap_or(""), 1.0),
            ),
            "face" | "face2" => {
                let mut indices = Vec::new();
                for s in &a {
                    if let Ok(i) = s.parse::<isize>() {
                        if i >= 0 && (i as usize) < section.verts.len() {
                            indices.push(i as usize);
                        }
                    }
                }
                if indices.len() >= 3 {
                    push_face(section, indices);
                }
            }
            "coordinates" => {
                if let Some(idx) = a.first().and_then(|s| s.parse::<isize>().ok()) {
                    let len = section.verts.len() as isize;
                    if len > 0 {
                        let i = idx.rem_euclid(len) as usize;
                        section.verts[i].uv = [
                            parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                            parse_f32(a.get(2).copied().unwrap_or(""), 0.0),
                        ];
                    }
                }
            }
            "translate" => {
                let v = [
                    parse_f32(a.first().copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(2).copied().unwrap_or(""), 0.0),
                ];
                transform_vertices(&mut section.verts, |p, n| {
                    ([p[0] + v[0], p[1] + v[1], p[2] + v[2]], n)
                });
            }
            "scale" => {
                let v = [
                    parse_f32(a.first().copied().unwrap_or(""), 1.0),
                    parse_f32(a.get(1).copied().unwrap_or(""), 1.0),
                    parse_f32(a.get(2).copied().unwrap_or(""), 1.0),
                ];
                transform_vertices(&mut section.verts, |p, n| {
                    (
                        [p[0] * v[0], p[1] * v[1], p[2] * v[2]],
                        [
                            n[0] / v[0].abs().max(1e-5),
                            n[1] / v[1].abs().max(1e-5),
                            n[2] / v[2].abs().max(1e-5),
                        ],
                    )
                });
            }
            "rotate" => {
                let axis = [
                    parse_f32(a.first().copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(2).copied().unwrap_or(""), 1.0),
                ];
                let angle = parse_f32(a.get(3).copied().unwrap_or(""), 0.0).to_radians();
                // OpenBVE's positive rotation is clockwise when looking along
                // the axis, the opposite sign to a right-handed rotation.
                transform_vertices(&mut section.verts, |p, n| {
                    (rotate_axis(p, axis, -angle), rotate_axis(n, axis, -angle))
                });
            }
            "shear" => {
                let d = [
                    parse_f32(a.first().copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(1).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(2).copied().unwrap_or(""), 0.0),
                ];
                let s = [
                    parse_f32(a.get(3).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(4).copied().unwrap_or(""), 0.0),
                    parse_f32(a.get(5).copied().unwrap_or(""), 0.0),
                ];
                let ratio = parse_f32(a.get(6).copied().unwrap_or(""), 0.0);
                transform_vertices(&mut section.verts, |p, n| {
                    let dlen = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]).sqrt().max(1e-6);
                    let slen = (s[0] * s[0] + s[1] * s[1] + s[2] * s[2]).sqrt().max(1e-6);
                    let dn = [d[0] / dlen, d[1] / dlen, d[2] / dlen];
                    let sn = [s[0] / slen, s[1] / slen, s[2] / slen];
                    let dot = p[0] * sn[0] + p[1] * sn[1] + p[2] * sn[2];
                    (
                        [
                            p[0] + dn[0] * ratio * dot,
                            p[1] + dn[1] * ratio * dot,
                            p[2] + dn[2] * ratio * dot,
                        ],
                        n,
                    )
                });
            }
            "mirror" => {
                let flags = [
                    parse_f32(a.first().copied().unwrap_or(""), 0.0) != 0.0,
                    parse_f32(a.get(1).copied().unwrap_or(""), 0.0) != 0.0,
                    parse_f32(a.get(2).copied().unwrap_or(""), 0.0) != 0.0,
                ];
                transform_vertices(&mut section.verts, |p, n| {
                    let mut q = p;
                    let mut m = n;
                    for i in 0..3 {
                        if flags[i] {
                            q[i] = -q[i];
                            m[i] = -m[i];
                        }
                    }
                    (q, m)
                });
            }
            "color" | "setcolor" => {
                if let Some(c) = parse_color(&a, 255) {
                    apply_color_to_existing(section, move |m| m.color = c);
                    section.current.color = c;
                }
            }
            "emissivecolor" | "setemissivecolor" => {
                if let Some(c) = parse_color(&a, 255) {
                    let e = [c[0], c[1], c[2]];
                    apply_color_to_existing(section, move |m| m.emissive = e);
                    section.current.emissive = e;
                }
            }
            "transparent" | "settransparent" => {
                if let Some(c) = parse_color(&a, 255) {
                    let t = [c[0], c[1], c[2]];
                    apply_color_to_existing(section, move |m| m.transparent = Some(t));
                    section.current.transparent = Some(t);
                }
            }
            "blendmode" => {
                section.additive = a
                    .first()
                    .is_some_and(|s| s.eq_ignore_ascii_case("additive"));
            }
            "load" | "loadtexture" | "settexture" => {
                // Load day,night: take the daytime texture, fall back to night.
                let day = a.first().copied().unwrap_or("").trim_matches('"');
                let night = a.get(1).copied().unwrap_or("").trim_matches('"');
                let chosen = if !day.is_empty() { day } else { night };
                if !chosen.is_empty() {
                    section.texture = Some(chosen.replace('\\', "/"));
                }
            }
            _ => {}
        }
    }

    let mut model = B3dModel {
        vertex_count: sections.iter().map(|s| s.verts.len()).sum(),
        face_count: sections.iter().map(|s| s.faces.len()).sum(),
        section_count: sections.len(),
        ..Default::default()
    };
    let mut parts: Vec<B3dPart> = Vec::new();
    let mut group_index: HashMap<MaterialKey, usize> = HashMap::new();
    for sec in &sections {
        // Keep each MeshBuilder section separate so a wheel cylinder can be
        // identified and spun on its own axle instead of merging with the
        // rest of the bogie or body that shares its material.
        group_index.clear();
        for face in &sec.faces {
            if face.indices.len() < 3 {
                continue;
            }
            let key = MaterialKey {
                texture: sec.texture.clone(),
                color: face.material.color,
                emissive: face.material.emissive,
                additive: sec.additive,
                transparent: face.material.transparent,
            };
            let idx = *group_index.entry(key.clone()).or_insert_with(|| {
                if let Some(t) = &key.texture {
                    if !model.textures.iter().any(|x| x.eq_ignore_ascii_case(t)) {
                        model.textures.push(t.clone());
                    }
                }
                parts.push(B3dPart {
                    texture: key.texture.clone(),
                    color: key.color,
                    emissive: key.emissive,
                    additive: key.additive,
                    transparent: key.transparent,
                    positions: Vec::new(),
                    normals: Vec::new(),
                    uvs: Vec::new(),
                    indices: Vec::new(),
                });
                parts.len() - 1
            });
            let part = &mut parts[idx];
            let a = Vec3::from(sec.verts[face.indices[0]].pos);
            let b = Vec3::from(sec.verts[face.indices[1]].pos);
            let c = Vec3::from(sec.verts[face.indices[2]].pos);
            let face_normal = (b - a).cross(c - a).normalize_or_zero();
            let face_normal = if face_normal == Vec3::ZERO {
                Vec3::Y
            } else {
                face_normal
            };
            let base = part.positions.len() as u32;
            for &vi in &face.indices {
                let v = &sec.verts[vi];
                let given = Vec3::from(v.normal);
                let n = if given.length_squared() > 1e-8 {
                    given.normalize()
                } else {
                    face_normal
                };
                part.positions.push(v.pos);
                part.normals.push([n.x, n.y, n.z]);
                part.uvs.push(v.uv);
            }
            for t in 1..face.indices.len() - 1 {
                part.indices
                    .extend([base, base + t as u32, base + t as u32 + 1]);
            }
        }
    }
    model.parts = parts;
    model.warnings = warnings;
    model
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_cube_cylinder_coordinates_and_transforms() {
        let text = "\
[MeshBuilder]
Load Textures/body.png, Textures/night.png
Cube 1, 2, 3
Translate 10, 0, -5
[MeshBuilder]
Color 10, 20, 30, 255
EmissiveColor 40, 50, 60
Cylinder 8, 0.5, 0.5, 2
Rotate 0, 0, 1, 90
Translate 0, 1, 0
[MeshBuilder]
Vertex -1, 0, 0, 0, 0, -1
Vertex 1, 0, 0, 0, 0, -1
Vertex 1, 1, 0, 0, 0, -1
Vertex -1, 1, 0, 0, 0, -1
Coordinates 0, 0, 0
Coordinates 1, 1, 0
Coordinates 2, 1, 1
Coordinates 3, 0, 1
Face2 0, 1, 2, 3
";
        let m = parse(text);
        assert_eq!(m.section_count, 3);
        assert_eq!(m.face_count, 6 + 8 + 2 + 1);
        assert_eq!(m.parts.len(), 3);
        let textured = m.parts.iter().find(|p| p.texture.is_some()).unwrap();
        assert_eq!(textured.texture.as_deref(), Some("Textures/body.png"));
        assert!(
            textured
                .positions
                .iter()
                .any(|p| (p[0] - 11.0).abs() < 1e-4)
        );
        assert!(
            m.parts
                .iter()
                .any(|p| p.color == [10, 20, 30, 255] && p.emissive == [40, 50, 60])
        );
        assert!(m.textures.contains(&"Textures/body.png".to_string()));
    }

    #[test]
    fn color_only_affects_existing_faces_and_supports_color_after_faces() {
        let text = "\
[MeshBuilder]
Cube 1, 1, 1
Color 10, 20, 30, 255
[MeshBuilder]
Vertex 0,0,0,0,0,1
Vertex 1,0,0,0,0,1
Vertex 1,1,0,0,0,1
Face 0,1,2
Color 200, 100, 50, 255
";
        let m = parse(text);
        assert!(m.parts.iter().any(|p| p.color == [10, 20, 30, 255]));
        assert!(m.parts.iter().any(|p| p.color == [200, 100, 50, 255]));
    }
}
