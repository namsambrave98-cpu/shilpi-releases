//! `design-studio-rvt <file.rvt> <file.ifc>`: reads a Revit project with BIMCraft's reader and writes what it
//! read as IFC4, which Design Studio then gives to its BIM engine. The last line printed says what came in:
//! `SHILPI_RVT {"levels":2,"elements":{"wall":4},"skipped":[...]}`, or `SHILPI_RVT_ERROR why`.

use std::collections::BTreeMap;
use std::path::Path;
use std::process::ExitCode;

fn convert(from: &Path, to: &Path) -> Result<serde_json::Value, String> {
    let name = from.file_stem().map_or_else(|| "Project".into(), |s| s.to_string_lossy().into_owned());
    let read = bimcraft_rvt::import_path(from, &name)?;
    let mut elements: BTreeMap<&str, usize> = BTreeMap::new();
    for e in read.model.elements.values() {
        *elements.entry(e.category()).or_default() += 1;
    }
    std::fs::write(to, bimcraft_core::ifc::export(&read.model)).map_err(|e| format!("the IFC file could not be written: {e}"))?;
    Ok(serde_json::json!({
        "levels": read.model.levels().len(),
        "elements": elements,
        "skipped": read.skipped,
    }))
}

fn main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    let [from, to] = &args[..] else {
        println!("SHILPI_RVT_ERROR usage: design-studio-rvt <file.rvt> <file.ifc>");
        return ExitCode::FAILURE;
    };
    match convert(Path::new(from), Path::new(to)) {
        Ok(said) => {
            println!("SHILPI_RVT {said}");
            ExitCode::SUCCESS
        }
        Err(why) => {
            println!("SHILPI_RVT_ERROR {}", why.replace(['\r', '\n'], " "));
            ExitCode::FAILURE
        }
    }
}
