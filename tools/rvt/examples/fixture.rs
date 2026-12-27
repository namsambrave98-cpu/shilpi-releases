//! Writes a small made-up Revit 2024 project (two levels, a wall and a pipe) for tests. No Autodesk
//! file is used. `cargo run --example fixture out.rvt`

use bimcraft_rvt::project_fixture::{
    Block, KIND_MATERIAL, Lev, Mat, Project, Rec, TypeRec, layers_bytes, line_bytes, name_bytes, orientation_bytes,
};

const WALLS: i64 = -2_000_011;
const PIPES: i64 = -2_008_044;
const MATERIALS: i64 = -2_000_700;

/// One end of a pipe as its data holds it (BIMCraft's `rvt/src/tests/pipes.rs`).
fn connector(index: u32, at: [f64; 3]) -> Vec<u8> {
    let mut b = vec![1, 0, 0, 0];
    for v in at {
        b.extend_from_slice(&v.to_le_bytes());
    }
    b.extend_from_slice(&288.7f64.to_le_bytes());
    b.extend_from_slice(&[3, 0, 0, 0]);
    b.extend_from_slice(&index.to_le_bytes());
    b.extend_from_slice(&[0xff; 4]);
    b
}

fn main() {
    let out = std::env::args_os().nth(1).expect("where to write the file");
    let mut p = Project::new(2024);
    p.levels = vec![Lev::new(10, "Level 1", 0.0), Lev::new(11, "Level 2", 10.0)];
    p.mats = vec![Mat { id: 700, name: "Brick".into(), look: None }];
    p.types = vec![TypeRec::new(500, WALLS), TypeRec::new(700, MATERIALS)];
    p.types[1].kind = KIND_MATERIAL;
    let mut wall_type = name_bytes("Brick wall");
    wall_type.extend(layers_bytes(&[(0.75, Some(700), 1)], 2024));
    p.data = vec![Block { id: 500, payload: wall_type }];
    // A wall 20 ft long and 10 ft tall on level 1.
    p.recs.push(Rec::new(100, WALLS).at([0.0, -0.375, 0.0, 20.0, 0.375, 10.0], &[10, 11, 500, 100]));
    let mut data = line_bytes(0.0, 20.0, [0.0, 0.0, 0.0], [1.0, 0.0, 0.0]);
    data.extend(orientation_bytes(0, 1, false, true));
    p.data.push(Block { id: 100, payload: data });
    // A level pipe, 0.5 ft across, 20 ft along x at 5 ft.
    p.recs.push(Rec::new(300, PIPES).at([0.0, 4.75, 4.75, 20.0, 5.25, 5.25], &[10, 11, 300]));
    let mut data = vec![0x44; 30];
    data.extend(connector(0, [0.0, 5.0, 5.0]));
    data.extend(vec![0x55; 20]);
    data.extend(connector(1, [20.0, 5.0, 5.0]));
    p.data.push(Block { id: 300, payload: data });
    std::fs::write(out, p.file()).expect("the file could not be written");
}
