#include <akriti/geometry.hpp>
#include <akriti/render/detail.hpp>

#include <algorithm>
#include <cmath>

namespace ak::render {

Camera detailCamera(const Object& o, const BBox& model) {
  const DetailView& d = *o.detail;
  Camera c;
  c.kind = viewFromName(d.kind);
  c.parallel = c.kind == ViewKind::Perspective && d.parallel;
  c.target = d.target, c.distance = d.distance;
  c.yawDeg = d.yaw, c.pitchDeg = d.pitch, c.rollDeg = d.roll, c.fovYDeg = d.fov;
  const layouts::Rect f = layouts::frameOf(o);
  c.orthoHeight = std::max(f.height() * d.scale, 1e-6);
  // Everything in front of and behind the target has to be inside the picture's depth.
  c.sceneRadius = model.valid() ? model.diagonal() / 2 + (model.center() - d.target).length() : 1000;
  return c;
}

void storeCamera(const Camera& c, const layouts::Rect& f, DetailView& d) {
  d.kind = viewName(c.kind);
  d.parallel = !c.perspective();
  d.target = c.target, d.distance = c.distance;
  d.yaw = c.yawDeg, d.pitch = c.pitchDeg, d.roll = c.rollDeg, d.fov = c.fovYDeg;
  if (d.parallel) d.scale = c.orthoHeight / std::max(f.height(), 1e-9);
}

DisplayOptions detailOptions(const Document& doc, const Object& o, double pixelsPerMm) {
  const DetailView& d = *o.detail;
  DisplayOptions p;
  p.view = {o.space, o.id};
  p.grid = p.axes = false;
  p.background = {1, 1, 1, 1};
  p.shaded = d.display == "Shaded" || d.display == "Ghosted";
  p.rendered = d.display == "Rendered";
  p.xray = d.display == "Ghosted";
  p.hiddenLine = d.display == "Hidden" || d.display == "Technical";
  p.hiddenDashed = d.display == "Technical";
  if (p.rendered) p.groundPlane = false;
  p.pixelsPerMm = float(pixelsPerMm);
  // Patterns are mm on paper: this many mm of model at the target.
  const layouts::Rect f = layouts::frameOf(o);
  p.patternScale = p.hatchScale =
      d.isParallel() ? d.scale : 2 * d.distance * std::tan(d.fov * 3.14159265358979323846 / 360) / std::max(f.height(), 1e-9);
  (void)doc;
  return p;
}

void printDetailsWith(Gpu& gpu) {
  layouts::setRasterizer([&gpu](const Document& doc, const Object& detail, int w, int h, const layouts::PrintOptions& po) {
    SceneCache cache(gpu);
    ViewportRenderer vr(gpu, cache);
    BBox box;
    for (auto& [id, o] : doc.state().objects)
      if (o->space == 0 && doc.isVisible(*o, {detail.space, detail.id, po.pane})) box.add(measure::box(*o));
    Camera cam = detailCamera(detail, box);
    const double perMm = w / std::max(layouts::frameOf(detail).width(), 1e-9);
    DisplayOptions opt = detailOptions(doc, detail, perMm * po.widthScale);
    opt.view.pane = po.pane;
    opt.printDisplay = true;
    opt.showSelection = false;                       // paper knows nothing of what is picked
    opt.displayColors = po.color == layouts::ColorMode::Display;
    opt.grayscale = po.color == layouts::ColorMode::Grayscale || po.color == layouts::ColorMode::Black;
    opt.linetypes = po.linetypes;
    std::vector<std::uint8_t> rgb(std::size_t(w) * h * 3);
    // In tiles, so a large sheet at 600 dpi does not need a texture its own size.
    const int step = 2048;
    for (int y = 0; y < h; y += step)
      for (int x = 0; x < w; x += step) {
        const int tw = std::min(step, w - x), th = std::min(step, h - y);
        cam.crop = Camera::Crop{double(x) / w, double(y) / h, double(x + tw) / w, double(y + th) / h};
        vr.resize(std::uint32_t(tw), std::uint32_t(th));
        vr.render(doc, cam, opt);
        auto px = vr.readPixels();
        if (px.size() < std::size_t(tw) * th * 4) return std::vector<std::uint8_t>{};
        for (int j = 0; j < th; ++j)
          for (int i = 0; i < tw; ++i) {
            const std::uint8_t* s = &px[(std::size_t(j) * tw + i) * 4];
            std::uint8_t* t = &rgb[(std::size_t(y + j) * w + x + i) * 3];
            if (opt.grayscale) t[0] = t[1] = t[2] = std::uint8_t(0.299 * s[0] + 0.587 * s[1] + 0.114 * s[2]);
            else t[0] = s[0], t[1] = s[1], t[2] = s[2];
          }
      }
    return rgb;
  });
}

}  // namespace ak::render
