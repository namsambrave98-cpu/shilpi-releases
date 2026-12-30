#include <cmath>
#include <akriti/ai/js.hpp>

#include <quickjs.h>

#include <chrono>

namespace ak::ai {

namespace {

struct Run {
  const JsNative* native = nullptr;
  std::chrono::steady_clock::time_point until{};
  std::function<double()> waited;
  double before = 0;
  bool limited = false, late = false, stopped = false;
  std::exception_ptr stop;
};

int interrupted(JSContext*, void* p) {
  auto* r = static_cast<Run*>(p);
  if (r->stopped) return 1;
  if (r->limited && std::chrono::steady_clock::now() > r->until) {
    if (r->waited)
      if (const double more = r->waited() - r->before; more > 0) {
        r->before += more;
        r->until += std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(more));
        if (std::chrono::steady_clock::now() <= r->until) return 0;
      }
    return r->late = true, 1;
  }
  return 0;
}

std::string text(JSContext* c, JSValueConst v) {
  std::size_t n = 0;
  const char* s = JS_ToCStringLen(c, &n, v);
  if (!s) {
    JS_FreeValue(c, JS_GetException(c));
    return {};
  }
  std::string out(s, n);
  JS_FreeCString(c, s);
  return out;
}

JSValue nativeCall(JSContext* c, JSValueConst, int argc, JSValueConst* argv) {
  auto* r = static_cast<Run*>(JS_GetContextOpaque(c));
  if (interrupted(nullptr, r)) return JS_ThrowInternalError(c, "stopped");
  std::string why;
  try {
    std::string out = (*r->native)(argc > 0 ? text(c, argv[0]) : "", argc > 1 ? text(c, argv[1]) : "[]");
    return out.empty() ? JS_UNDEFINED : JS_NewStringLen(c, out.data(), out.size());
  } catch (const JsStop&) {
    r->stopped = true;
  } catch (const std::exception& e) {
    why = e.what();
  } catch (...) {
    why = "the geometry kernel reported an error";
  }
  JSValue e = JS_NewError(c);
  JS_DefinePropertyValueStr(c, e, "message", JS_NewStringLen(c, why.data(), why.size()), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
  JS_Throw(c, e);
  if (r->stopped) JS_SetUncatchableError(c, e);
  return JS_EXCEPTION;
}

std::string problem(JSContext* c, const Run& r, double seconds) {
  JSValue e = JS_GetException(c);
  std::string s = text(c, e);
  // The first line of the program that shows in the trace: "    at f (script:12:3)".
  std::string line;
  if (JS_IsObject(e)) {
    JSValue st = JS_GetPropertyStr(c, e, "stack");
    std::string t = JS_IsString(st) ? text(c, st) : "";
    JS_FreeValue(c, st);
    if (auto at = t.find("script:"); at != std::string::npos)
      for (at += 7; at < t.size() && t[at] >= '0' && t[at] <= '9'; ++at) line += t[at];
  }
  JS_FreeValue(c, e);
  if (r.late) s = "the script ran longer than " + std::to_string(int(std::ceil(seconds))) + (seconds > 1 ? " seconds" : " second");
  if (s.rfind("Error: ", 0) == 0) s = s.substr(7);
  return s + (line.empty() ? "" : " (line " + line + ")");
}

}  // namespace

JsResult runJs(const std::string& code, const std::string& prelude, const JsNative& native, const JsLimits& limits) {
  Run r;
  r.native = &native;
  r.limited = limits.seconds > 0;
  r.waited = limits.waited;
  if (r.waited) r.before = r.waited();
  if (r.limited)
    r.until = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(limits.seconds));
  JsResult out;
  JSRuntime* rt = JS_NewRuntime();
  JS_SetMemoryLimit(rt, limits.memory);
  JS_SetMaxStackSize(rt, std::size_t(512) << 10);
  JS_SetInterruptHandler(rt, interrupted, &r);
  JSContext* c = JS_NewContext(rt);
  JS_SetContextOpaque(c, &r);
  {
    JSValue g = JS_GetGlobalObject(c);
    JS_SetPropertyStr(c, g, "__n", JS_NewCFunction(c, nativeCall, "native", 2));
    JS_FreeValue(c, g);
  }
  JSValue p = JS_Eval(c, prelude.data(), prelude.size(), AK_APP_SLUG, JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(p)) out.error = "inside " AK_APP_NAME ": " + problem(c, r, limits.seconds);
  JS_FreeValue(c, p);
  if (out.error.empty()) {
    // As plain statements first, whose last value is the result; when that does not even compile, as the
    // body of a function, where `return` is allowed. Both keep the line numbers.
    JSValue f = JS_Eval(c, code.data(), code.size(), "script", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(f)) {
      const std::string first = problem(c, r, limits.seconds);   // takes the exception
      const std::string body = "(function(){" + code + "\n})()";
      f = JS_Eval(c, body.data(), body.size(), "script", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
      if (JS_IsException(f)) {
        JS_FreeValue(c, JS_GetException(c));
        f = JS_UNDEFINED;
        out.error = first;
      }
    }
    JSValue v = !out.error.empty() ? JS_UNDEFINED : JS_EvalFunction(c, f);
    JSValue j = JS_UNDEFINED;
    if (out.error.empty() && !JS_IsException(v)) j = JS_JSONStringify(c, v, JS_UNDEFINED, JS_UNDEFINED);
    if (!out.error.empty()) {
    } else if (JS_IsException(v) || JS_IsException(j)) out.error = problem(c, r, limits.seconds);
    else {
      out.ok = true;
      if (JS_IsString(j)) out.value = text(c, j);
    }
    JS_FreeValue(c, j);
    JS_FreeValue(c, v);
  }
  JS_FreeContext(c);
  JS_FreeRuntime(rt);
  if (r.stopped) throw JsStop{};
  return out;
}

}  // namespace ak::ai
