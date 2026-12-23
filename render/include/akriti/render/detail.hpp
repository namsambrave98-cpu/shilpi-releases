// Akriti render: layout details. The camera that shows the model as a detail on a page
// does, the way each display mode draws it, and pictures of details for print.
#pragma once

#include <akriti/layouts.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/render/viewport.hpp>

namespace ak::render {

// Its picture has the frame's proportions; orthoHeight is the frame's height times the scale.
Camera detailCamera(const Object& detail, const BBox& model);
// A camera moved by hand back into the detail: view, target and scale.
void storeCamera(const Camera& cam, const layouts::Rect& frame, DetailView& d);
// `pixelsPerMm`: how many pixels one mm of page takes.
DisplayOptions detailOptions(const Document& doc, const Object& detail, double pixelsPerMm);
// Shaded and rendered details print as pictures drawn with this graphics card.
void printDetailsWith(Gpu& gpu);

}  // namespace ak::render
