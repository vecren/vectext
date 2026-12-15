module;
#include <rstd/macro.hpp>

export module vectext:platform.web;
import :layout;
import :types;
import rstd;
import wasmto;

using namespace rstd::prelude;
using namespace rstd::literals;
using wasmto::JsError;
using wasmto::JsValue;

namespace vectext::canvas {
[[wasmto::bindgen(import, js_namespace("textCanvas"), js_name("create"))]]
auto create(u32 width, u32 height) -> Result<JsValue, JsError>;
[[wasmto::bindgen(import, method, js_name("getContext"))]]
auto context(JsValue receiver, ref<str> type, JsValue settings) -> Result<JsValue, JsError>;
[[wasmto::bindgen(import, method, js_name("measureText"))]]
auto measure(JsValue receiver, ref<str> text) -> Result<JsValue, JsError>;
[[wasmto::bindgen(import, method, js_name("fillText"))]]
auto fill(JsValue receiver, ref<str> text, f64 x, f64 y) -> Result<empty, JsError>;
[[wasmto::bindgen(import, method, js_name("strokeText"))]]
auto stroke(JsValue receiver, ref<str> text, f64 x, f64 y) -> Result<empty, JsError>;
[[wasmto::bindgen(import, method, js_name("setTransform"))]]
auto transform(JsValue receiver, f64 a, f64 b, f64 c, f64 d, f64 x, f64 y)
    -> Result<empty, JsError>;
[[wasmto::bindgen(import, method, js_name("clearRect"))]]
auto clear(JsValue receiver, f64 x, f64 y, f64 width, f64 height) -> Result<empty, JsError>;
[[wasmto::bindgen(import, method, js_name("getImageData"))]]
auto image(JsValue receiver, u32 x, u32 y, u32 width, u32 height) -> Result<JsValue, JsError>;
} // namespace vectext::canvas

export namespace vectext {
struct CanvasMetrics {
    Scalar advance{};
    Rect ink;
    Scalar ascent{}, descent{};
};
struct CanvasPaint {
    GlyphForeground color;
    Scalar opacity{1}, stroke{};
    bool operator==(const CanvasPaint &) const = default;
};

class TextCanvas {
    JsValue surface_, context_;
    Index width_{1}, height_{1};
    String font_;
    Option<CanvasPaint> paint_;

    TextCanvas(JsValue surface, JsValue context)
        : surface_(rstd::move(surface)), context_(rstd::move(context)) {}

    void font(ref<str> style) {
        if (style == font_.as_str())
            return;
        context_.set_property("font"_str, JsValue::string(style));
        font_ = String::make(style);
    }

  public:
    static auto create() -> Result<TextCanvas, TextError> {
        auto surface = rstd_try(canvas::create(1_u32, 1_u32), Err(TextError::Font));
        auto options = JsValue::object();
        options.set_property("willReadFrequently"_str, JsValue::boolean(true));
        auto context =
            rstd_try(canvas::context(surface, "2d"_str, rstd::move(options)), Err(TextError::Font));
        if (!context.is_object())
            return Err(TextError::Font);
        return Ok(TextCanvas(rstd::move(surface), rstd::move(context)));
    }

    auto measure(CanvasGlyph glyph) -> Result<CanvasMetrics, TextError> {
        font(glyph.font);
        auto metrics = rstd_try(canvas::measure(context_, glyph.text), Err(TextError::Font));
        auto number = [&](ref<str> name) {
            return metrics.property(name).as_number().unwrap_or(f64{}).to_primitive();
        };
        const auto left = number("actualBoundingBoxLeft"_str);
        const auto right = number("actualBoundingBoxRight"_str);
        const auto top = number("actualBoundingBoxAscent"_str);
        const auto bottom = number("actualBoundingBoxDescent"_str);
        return Ok(CanvasMetrics{
            number("width"_str),
            {-left, -top, rstd::cmp::max(0., left + right), rstd::cmp::max(0., top + bottom)},
            number("fontBoundingBoxAscent"_str),
            number("fontBoundingBoxDescent"_str)});
    }

    auto begin(Index width, Index height, Scalar scale) -> Result<empty, TextError> {
        if (!width || !height || !finite(scale) || scale <= 0 || width > 16384 || height > 16384 ||
            Serial(width) * height > 16777216)
            return Err(TextError::Limit);
        if (width > width_ || height > height_) {
            const auto wider = rstd::cmp::max(width, width_);
            const auto taller = rstd::cmp::max(height, height_);
            const auto grow = Serial(wider) * taller <= 16777216;
            width_ = grow ? wider : width;
            height_ = grow ? taller : height;
            surface_.set_property("width"_str, JsValue::number(f64(width_)));
            surface_.set_property("height"_str, JsValue::number(f64(height_)));
            font_ = {};
            paint_ = None();
            context_.set_property("lineJoin"_str, JsValue::string("round"_str));
        } else {
            rstd_try(canvas::transform(context_, 1_f64, {}, {}, 1_f64, {}, {}),
                     Err(TextError::Raster));
            rstd_try(canvas::clear(context_, {}, {}, f64(width), f64(height)),
                     Err(TextError::Raster));
        }
        rstd_try(canvas::transform(context_, f64(scale), {}, {}, f64(scale), {}, {}),
                 Err(TextError::Raster));
        return Ok(empty{});
    }

    auto draw(CanvasGlyph glyph, Point baseline, CanvasPaint paint) -> Result<empty, TextError> {
        if (!paint.opacity)
            return Ok(empty{});
        font(glyph.font);
        if (!paint_ || *paint_ != paint) {
            const auto &c = paint.color;
            const auto rgb =
                rstd::format("rgb({},{},{})", unsigned(c.r), unsigned(c.g), unsigned(c.b));
            context_.set_property(paint.stroke ? "strokeStyle"_str : "fillStyle"_str,
                                  JsValue::string(rgb.as_str()));
            context_.set_property("globalAlpha"_str, JsValue::number(f64(paint.opacity)));
            if (paint.stroke)
                context_.set_property("lineWidth"_str, JsValue::number(f64(paint.stroke * 2)));
            paint_ = Some(CanvasPaint(paint));
        }
        auto x = f64(baseline.x), y = f64(baseline.y);
        if (paint.stroke)
            rstd_try(canvas::stroke(context_, glyph.text, x, y), Err(TextError::Raster));
        else
            rstd_try(canvas::fill(context_, glyph.text, x, y), Err(TextError::Raster));
        return Ok(empty{});
    }

    auto pixels(Index width, Index height) const -> Result<Vec<byte>, TextError> {
        if (!width || !height || width > width_ || height > height_)
            return Err(TextError::InvalidValue);
        auto data = rstd_try(canvas::image(context_, {}, {}, u32(width), u32(height)),
                             Err(TextError::Raster));
        auto pixels = data.property("data"_str);
        auto buffer = wasmto::ArrayBuffer(pixels.property("buffer"_str));
        auto offset = pixels.property("byteOffset"_str).as_number().unwrap_or(f64{});
        Vec<byte> result;
        result.resize(usize(width * height * 4), byte{});
        rstd_try(buffer.copy_to(result.as_mut_slice().as_mut_ref(), offset.as_cast<u64>()),
                 Err(TextError::Raster));
        return Ok(rstd::move(result));
    }
};
} // namespace vectext
