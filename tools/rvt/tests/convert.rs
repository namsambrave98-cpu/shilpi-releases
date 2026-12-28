//! The program on a made-up Revit file: a wall and a pipe come out in the IFC.

use std::process::Command;

#[test]
fn a_revit_file_becomes_ifc() {
    let folder = std::path::Path::new(env!("CARGO_TARGET_TMPDIR"));
    let (rvt, ifc) = (folder.join("house.rvt"), folder.join("house.ifc"));
    let made = Command::new(env!("CARGO")).args(["run", "--quiet", "--example", "fixture", "--"]).arg(&rvt).status().unwrap();
    assert!(made.success());
    let out = Command::new(env!("CARGO_BIN_EXE_design-studio-rvt")).arg(&rvt).arg(&ifc).output().unwrap();
    let said = String::from_utf8_lossy(&out.stdout);
    assert!(out.status.success(), "{said}");
    println!("{said}");
    let text = std::fs::read_to_string(&ifc).unwrap();
    for class in ["IFCBUILDINGSTOREY(", "IFCWALL", "IFCPIPESEGMENT("] {
        assert!(text.contains(class), "no {class} in {said}");
    }
}

#[test]
fn a_file_that_is_not_revit_is_said_so() {
    let folder = std::path::Path::new(env!("CARGO_TARGET_TMPDIR"));
    let bad = folder.join("bad.rvt");
    std::fs::write(&bad, b"not a Revit file").unwrap();
    let out = Command::new(env!("CARGO_BIN_EXE_design-studio-rvt")).arg(&bad).arg(folder.join("bad.ifc")).output().unwrap();
    assert!(!out.status.success());
    assert!(String::from_utf8_lossy(&out.stdout).starts_with("SHILPI_RVT_ERROR "));
}
