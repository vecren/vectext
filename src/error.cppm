export module vectext.error;
import rstd;

export namespace vectext {
enum class [[pmacro::derive("rstd::Debug", "rstd::Display", "rstd::TryFrom")]] TextError {
    InvalidValue,
    InvalidUtf8,
    InvalidIndex,
    Limit,
    Font,
    Layout,
    Raster,
    Unsupported
};
}

export template <>
struct rstd::Impl<rstd::error::Error, vectext::TextError> : rstd::ImplBase<vectext::TextError> {};
