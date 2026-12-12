#include "Gfx.hpp"

#define NANOVG_GLES2_IMPLEMENTATION
#include <nanovg_gl.h>
#include <nanovg_gl_utils.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace cozy {

namespace {

const char* CARD_VERT_SRC = R"GLSL(
attribute vec3 aLocalPos;
attribute vec2 aTexCoord;
uniform vec2 uLogicalSize;
uniform vec2 uPivotCenter;
uniform vec3 uTranslate;
uniform float uRotateY;
uniform float uRotateZ;
uniform float uScale;
uniform float uPerspective;
uniform float uOriginX;
varying vec2 vUV;
varying vec2 vCardPos;

void main() {
  float lx = (aLocalPos.x - uOriginX) * uScale;
  float ly = aLocalPos.y * uScale;

  // RotateZ (2D screen plane)
  float cz = cos(uRotateZ);
  float sz = sin(uRotateZ);
  float rzX = lx * cz - ly * sz;
  float rzY = lx * sz + ly * cz;

  // Restore origin offset before RotateY? Matches CSS transform-origin:
  // If uOriginX != 0, rotate around (uOriginX, 0) in scaled space
  float px = rzX + uOriginX * uScale;
  float py = rzY;

  // RotateY around center (CSS: +ry rotates +Z toward +X, so z' = -x*sin(ry))
  float cy = cos(uRotateY);
  float sy = sin(uRotateY);
  float wx = px * cy + uTranslate.x;
  float wy = py + uTranslate.y;
  float wz = -px * sy + uTranslate.z;

  float wClip = max(0.05, 1.0 - wz / uPerspective);
  float sx = uPivotCenter.x * wClip + wx;
  float sy_screen = uPivotCenter.y * wClip + wy;

  float ndcX_w = (sx / (uLogicalSize.x * 0.5)) - wClip;
  float ndcY_w = wClip - (sy_screen / (uLogicalSize.y * 0.5));

  gl_Position = vec4(ndcX_w, ndcY_w, 0.0, wClip);
  vUV = aTexCoord;
  vCardPos = aLocalPos.xy;
}
)GLSL";

const char* CARD_FRAG_SRC = R"GLSL(
precision highp float;
uniform sampler2D uTex;
uniform vec2 uCardSize;
uniform float uRadius;
uniform float uRingWidth;
uniform float uRingInset;
uniform vec4 uRingColor;
uniform float uAlpha;
uniform float uBrightness;
uniform float uProgressPct; // < 0 means hidden
uniform vec4 uProgressColor;
uniform float uIsRefl;
uniform float uReflRatio;
varying vec2 vUV;
varying vec2 vCardPos;

float sdRoundedBox(vec2 p, vec2 b, float r) {
  vec2 q = abs(p) - b + vec2(r);
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
  vec2 halfSize = uCardSize * 0.5;
  vec2 p = vCardPos;
  if (uIsRefl > 0.5) {
    // Reflection local Y ranges from (cardH/2 + 5) to (cardH/2 + 5 + reflH)
    float reflTop = halfSize.y + 5.0;
    float yFromTop = vCardPos.y - reflTop;
    float reflH = uCardSize.y * uReflRatio;
    float t = clamp(yFromTop / max(1.0, reflH), 0.0, 1.0);
    // Flip vertically onto reflected card coordinates
    float cardY = halfSize.y - yFromTop;
    p = vec2(vCardPos.x, cardY);

    float d = sdRoundedBox(p, halfSize, uRadius);
    float maskAA = smoothstep(0.65, -0.65, d);
    if (maskAA <= 0.001) discard;

    // Sample flipped FBO texture (GL FBO uv.y=1 is top -> uv.y=0 is bottom, so card bottom is uv.y=0)
    float u = (vCardPos.x + halfSize.x) / uCardSize.x;
    float v = clamp(yFromTop / uCardSize.y, 0.0, 1.0);
    vec4 texCol = texture2D(uTex, vec2(u, v));
    vec3 rgb = texCol.rgb / max(texCol.a, 0.001);
    rgb *= uBrightness;

    // Exact CSS floor-reflection alpha stops: 0%->0.72, 45%->0.28, 92%->0
    float fade = 0.0;
    if (t < 0.45) {
      fade = mix(0.72, 0.28, t / 0.45);
    } else if (t < 0.92) {
      fade = mix(0.28, 0.0, (t - 0.45) / 0.47);
    }
    gl_FragColor = vec4(rgb, maskAA * fade * uAlpha);
    return;
  }

  float d = sdRoundedBox(p, halfSize, uRadius);

  // Sample cover FBO texture (clamp inside edge for outer ring AA)
  vec2 uvClamped = clamp(vUV, vec2(0.002), vec2(0.998));
  vec4 texCol = texture2D(uTex, uvClamped);
  vec3 baseRgb = texCol.rgb / max(texCol.a, 0.001);

  // Subtle 3px bottom progress bar
  float yFromBottom = halfSize.y - vCardPos.y;
  if (uProgressPct >= 0.0 && yFromBottom >= 0.0 && yFromBottom <= 3.0) {
    float xNorm = (vCardPos.x + halfSize.x) / uCardSize.x;
    vec3 trackCol = mix(baseRgb, vec3(0.0), 0.55);
    baseRgb = (xNorm <= uProgressPct) ? uProgressColor.rgb : trackCol;
  }

  baseRgb *= uBrightness;

  // Inner subtle ring: ring-1 ring-inset rgba(255,255,255,0.15)
  float innerRim = smoothstep(-1.5, -0.5, d) * (1.0 - smoothstep(-0.5, 0.35, d));
  baseRgb = mix(baseRgb, vec3(1.0), innerRim * 0.15);

  float bodyAlpha = smoothstep(0.65, -0.65, d);

  // Flush outer or inset ring border (zero gap at corners!)
  float ringCov = 0.0;
  if (uRingWidth > 0.01 && uRingColor.a > 0.001) {
    float outerBound = uRingInset > 0.5 ? 0.0 : uRingWidth;
    float innerBound = uRingInset > 0.5 ? -uRingWidth : 0.0;
    ringCov = smoothstep(outerBound + 0.65, outerBound - 0.65, d) *
              smoothstep(innerBound - 0.65, innerBound + 0.65, d);
    ringCov *= uRingColor.a;
  }

  float totalAlpha = clamp(max(bodyAlpha, ringCov), 0.0, 1.0) * uAlpha;
  if (totalAlpha <= 0.001) discard;

  vec3 finalRgb = mix(baseRgb, uRingColor.rgb, clamp(ringCov / max(max(bodyAlpha, ringCov), 0.001), 0.0, 1.0));
  // If mostly outside body (outer ring), ensure pure ring color
  if (d > 0.0) finalRgb = uRingColor.rgb;
  gl_FragColor = vec4(finalRgb, totalAlpha);
}
)GLSL";

const char* GLOW_VERT_SRC = R"GLSL(
attribute vec3 aLocalPos;
uniform vec2 uLogicalSize;
uniform vec2 uPivotCenter;
uniform vec3 uTranslate;
uniform float uRotateY;
uniform float uRotateZ;
uniform float uScale;
uniform float uPerspective;
uniform float uOriginX;
varying vec2 vLocalPos;

void main() {
  float lx = (aLocalPos.x - uOriginX) * uScale;
  float ly = aLocalPos.y * uScale;
  float cz = cos(uRotateZ);
  float sz = sin(uRotateZ);
  float rzX = lx * cz - ly * sz;
  float rzY = lx * sz + ly * cz;
  float px = rzX + uOriginX * uScale;
  float py = rzY;

  float cy = cos(uRotateY);
  float sy = sin(uRotateY);
  float wx = px * cy + uTranslate.x;
  float wy = py + uTranslate.y;
  float wz = -px * sy + uTranslate.z;

  float wClip = max(0.05, 1.0 - wz / uPerspective);
  float sx = uPivotCenter.x * wClip + wx;
  float sy_screen = uPivotCenter.y * wClip + wy;

  float ndcX_w = (sx / (uLogicalSize.x * 0.5)) - wClip;
  float ndcY_w = wClip - (sy_screen / (uLogicalSize.y * 0.5));
  gl_Position = vec4(ndcX_w, ndcY_w, 0.0, wClip);
  vLocalPos = aLocalPos.xy;
}
)GLSL";

const char* GLOW_FRAG_SRC = R"GLSL(
precision highp float;
uniform vec2 uCardSize;
uniform float uRadius;
uniform float uSpread;
uniform float uOffsetY;
uniform vec4 uColor;
varying vec2 vLocalPos;

float sdRoundedBox(vec2 p, vec2 b, float r) {
  vec2 q = abs(p) - b + vec2(r);
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
  vec2 p = vLocalPos - vec2(0.0, uOffsetY);
  float d = sdRoundedBox(p, uCardSize * 0.5, uRadius);
  float distOut = max(0.0, d);
  float t = clamp(distOut / max(1.0, uSpread), 0.0, 1.0);
  float falloff = pow(1.0 - t, 2.1);
  if (falloff * uColor.a <= 0.002) discard;
  gl_FragColor = vec4(uColor.rgb, falloff * uColor.a);
}
)GLSL";

const char* QUAD_VERT_SRC = R"GLSL(
attribute vec2 aPos;
attribute vec2 aUV;
varying vec2 vUV;
void main() {
  gl_Position = vec4(aPos, 0.0, 1.0);
  vUV = aUV;
}
)GLSL";

const char* QUAD_FRAG_SRC = R"GLSL(
precision mediump float;
uniform sampler2D uTex;
uniform float uAlpha;
varying vec2 vUV;
void main() {
  vec4 c = texture2D(uTex, vUV);
  gl_FragColor = vec4(c.rgb / max(c.a, 0.001), c.a * uAlpha);
}
)GLSL";

const char* CURL_VERT_SRC = R"GLSL(
attribute vec2 aPos;
attribute vec2 aUV;
uniform vec2 uLogicalSize;
uniform vec2 uVirtualSize;
uniform vec2 uSpreadSize;
uniform vec2 uAreaCenter;
uniform float uZoom;
uniform float uRotRad;
varying vec2 vUV;
varying vec2 vVirtualPos;

void main() {
  vec2 vp = uAreaCenter + (aPos - uSpreadSize * 0.5) * uZoom;
  vVirtualPos = vp;
  vec2 c = vp - uVirtualSize * 0.5;
  float cr = cos(uRotRad);
  float sr = sin(uRotRad);
  vec2 scr = uLogicalSize * 0.5 + vec2(c.x * cr - c.y * sr, c.x * sr + c.y * cr);
  gl_Position = vec4(scr.x / (uLogicalSize.x * 0.5) - 1.0,
                     1.0 - scr.y / (uLogicalSize.y * 0.5),
                     0.0, 1.0);
  vUV = aUV;
}
)GLSL";

const char* CURL_FRAG_SRC = R"GLSL(
precision highp float;
uniform sampler2D uTex;
uniform vec2 uVirtualSize;
uniform vec2 uClipY;
uniform vec3 uSheetColor;
uniform float uTexAlpha;
uniform float uAlpha;
varying vec2 vUV;
varying vec2 vVirtualPos;

void main() {
  if (vVirtualPos.x < -0.5 || vVirtualPos.x > uVirtualSize.x + 0.5 ||
      vVirtualPos.y < uClipY.x - 0.5 || vVirtualPos.y > uClipY.y + 0.5) {
    discard;
  }
  vec4 c = texture2D(uTex, clamp(vUV, vec2(0.0005), vec2(0.9995)));
  vec3 texRgb = (c.a > 0.001) ? (c.rgb / c.a) : uSheetColor;
  vec3 outRgb = mix(uSheetColor, texRgb, clamp(uTexAlpha * c.a, 0.0, 1.0));
  gl_FragColor = vec4(outRgb, uAlpha);
}
)GLSL";

GLuint compileShader(GLenum type, const char* src) {
  GLuint sh = glCreateShader(type);
  glShaderSource(sh, 1, &src, nullptr);
  glCompileShader(sh);
  GLint ok = 0;
  glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[512];
    glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
    std::fprintf(stderr, "Shader error: %s\n", log);
    glDeleteShader(sh);
    return 0;
  }
  return sh;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
  GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
  GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
  if (!vs || !fs) {
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    return 0;
  }
  GLuint prog = glCreateProgram();
  glAttachShader(prog, vs);
  glAttachShader(prog, fs);
  glLinkProgram(prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[512];
    glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
    std::fprintf(stderr, "Program link error: %s\n", log);
    glDeleteProgram(prog);
    return 0;
  }
  return prog;
}

} // namespace

Gfx::~Gfx() { shutdown(); }

bool Gfx::init(const std::string& assetsFontsDir) {
  vg_ = nvgCreateGLES2(NVG_ANTIALIAS | NVG_STENCIL_STROKES);
  if (!vg_) {
    std::fprintf(stderr, "Failed to init NanoVG GLES2\n");
    return false;
  }
  loadFonts(assetsFontsDir);
  if (!initShaders()) return false;
  return true;
}

void Gfx::shutdown() {
  for (auto& kv : coverFbos_) {
    if (kv.second.fb) nvgluDeleteFramebuffer(kv.second.fb);
  }
  coverFbos_.clear();

  if (vg_) {
    for (auto& kv : images_) {
      if (kv.second.nvgHandle > 0) {
        nvgDeleteImage(vg_, kv.second.nvgHandle);
      }
    }
    images_.clear();
  }

  if (cardProg_) { glDeleteProgram(cardProg_); cardProg_ = 0; }
  if (glowProg_) { glDeleteProgram(glowProg_); glowProg_ = 0; }
  if (quadProg_) { glDeleteProgram(quadProg_); quadProg_ = 0; }
  if (curlProg_) { glDeleteProgram(curlProg_); curlProg_ = 0; }

  if (vg_) {
    nvgDeleteGLES2(vg_);
    vg_ = nullptr;
  }
}

void Gfx::setViewportSize(int fbW, int fbH) {
  fbWidth_ = std::max(1, fbW);
  fbHeight_ = std::max(1, fbH);
}

void Gfx::loadFonts(const std::string& fontsDir) {
  auto tryFont = [&](const char* name, const char* file) -> int {
    std::string p1 = fontsDir + "/" + file;
    int id = nvgCreateFont(vg_, name, p1.c_str());
    if (id >= 0) return id;
    std::string p2 = std::string("assets/fonts/") + file;
    id = nvgCreateFont(vg_, name, p2.c_str());
    if (id >= 0) return id;
    std::fprintf(stderr, "Warning: missing font %s\n", p1.c_str());
    return -1;
  };

  int sans = tryFont("sans", "PlusJakartaSans-Regular.ttf");
  int sansMed = tryFont("sans-medium", "PlusJakartaSans-Medium.ttf");
  int sansSemi = tryFont("sans-semi", "PlusJakartaSans-SemiBold.ttf");
  int sansBold = tryFont("sans-bold", "PlusJakartaSans-Bold.ttf");
  int sansItalic = tryFont("sans-italic", "PlusJakartaSans-Italic.ttf");
  int display = tryFont("display", "Fraunces-SemiBold.ttf");
  int displayBold = tryFont("display-bold", "Fraunces-Bold.ttf");
  int serif = tryFont("serif", "Literata-Regular.ttf");
  int serifItalic = tryFont("serif-italic", "Literata-Italic.ttf");
  int mono = tryFont("mono", "JetBrainsMono-Regular.ttf");
  int monoSemi = tryFont("mono-semi", "JetBrainsMono-SemiBold.ttf");

  if (sans >= 0) {
    if (sansMed >= 0) nvgAddFallbackFontId(vg_, sansMed, sans);
    if (sansSemi >= 0) nvgAddFallbackFontId(vg_, sansSemi, sans);
    if (sansBold >= 0) nvgAddFallbackFontId(vg_, sansBold, sans);
    if (sansItalic >= 0) nvgAddFallbackFontId(vg_, sansItalic, sans);
    if (display >= 0) nvgAddFallbackFontId(vg_, display, sans);
    if (displayBold >= 0) nvgAddFallbackFontId(vg_, displayBold, sans);
    if (serif >= 0) nvgAddFallbackFontId(vg_, serif, sans);
    if (serifItalic >= 0) nvgAddFallbackFontId(vg_, serifItalic, sans);
    if (mono >= 0) nvgAddFallbackFontId(vg_, mono, sans);
    if (monoSemi >= 0) nvgAddFallbackFontId(vg_, monoSemi, sans);
  }
}

bool Gfx::initShaders() {
  cardProg_ = linkProgram(CARD_VERT_SRC, CARD_FRAG_SRC);
  glowProg_ = linkProgram(GLOW_VERT_SRC, GLOW_FRAG_SRC);
  quadProg_ = linkProgram(QUAD_VERT_SRC, QUAD_FRAG_SRC);
  curlProg_ = linkProgram(CURL_VERT_SRC, CURL_FRAG_SRC);
  return cardProg_ && glowProg_ && quadProg_ && curlProg_;
}

void Gfx::uploadDecodedImage(const DecodedImage& img) {
  if (!vg_ || !img.ok || img.width <= 0 || img.height <= 0 || img.rgba.empty()) return;

  auto it = images_.find(img.key);
  if (it != images_.end()) {
    if (it->second.nvgHandle > 0) nvgDeleteImage(vg_, it->second.nvgHandle);
    images_.erase(it);
  }

  bool isIncomingThumb = (img.key.rfind("thumb:", 0) == 0);
  // Keep ample texture budget (80 slots) and avoid evicting active reader pages when loading library thumbs
  while (images_.size() >= 80) {
    size_t thumbCount = 0;
    for (const auto& kv : images_) {
      if (kv.first.rfind("thumb:", 0) == 0) ++thumbCount;
    }
    auto victim = images_.end();
    if (!isIncomingThumb || thumbCount > 44) {
      for (auto jt = images_.begin(); jt != images_.end(); ++jt) {
        if (jt->first.rfind("thumb:", 0) == 0) {
          if (victim == images_.end() || jt->second.lastUsedTick < victim->second.lastUsedTick) {
            victim = jt;
          }
        }
      }
    }
    if (victim == images_.end()) {
      victim = images_.begin();
      for (auto jt = images_.begin(); jt != images_.end(); ++jt) {
        if (jt->second.lastUsedTick < victim->second.lastUsedTick) victim = jt;
      }
    }
    if (victim == images_.end()) break;
    if (victim->second.nvgHandle > 0) nvgDeleteImage(vg_, victim->second.nvgHandle);
    images_.erase(victim);
  }

  int handle = nvgCreateImageRGBA(vg_, img.width, img.height, 0, img.rgba.data());
  if (handle > 0) {
    CachedImage ci;
    ci.nvgHandle = handle;
    ci.width = img.width;
    ci.height = img.height;
    ci.lastUsedTick = ++tick_;
    ci.edgeColor = img.edgeColor;
    ci.hasEdgeColor = img.hasEdgeColor;
    ci.edgeProfile = img.edgeProfile;
    ci.cropBox = img.cropBox;
    ci.cropEdgeProfile = img.cropEdgeProfile;
    images_[img.key] = ci;
    if (isIncomingThumb) {
      invalidateBookCover(img.key.substr(6));
    }
  }
}

void Gfx::invalidateBookImages(const std::string& bookId) {
  std::string cbzPrefix = "cbz:" + bookId + ":";
  std::string pdfPrefix = "pdf:" + bookId + ":";
  std::string epubPrefix = "epub:" + bookId + ":";
  for (auto it = images_.begin(); it != images_.end();) {
    if (it->first.rfind(cbzPrefix, 0) == 0 ||
        it->first.rfind(pdfPrefix, 0) == 0 ||
        it->first.rfind(epubPrefix, 0) == 0) {
      if (it->second.nvgHandle > 0) nvgDeleteImage(vg_, it->second.nvgHandle);
      it = images_.erase(it);
    } else {
      ++it;
    }
  }
}

void Gfx::invalidateBookCover(const std::string& bookId) {
  auto it = coverFbos_.find(bookId);
  if (it != coverFbos_.end()) {
    if (it->second.fb) nvgluDeleteFramebuffer(it->second.fb);
    coverFbos_.erase(it);
  }
}

int Gfx::getImageHandle(const std::string& key) {
  auto it = images_.find(key);
  if (it == images_.end()) return 0;
  it->second.lastUsedTick = ++tick_;
  return it->second.nvgHandle;
}

bool Gfx::getImageSize(const std::string& key, int& outW, int& outH) {
  auto it = images_.find(key);
  if (it == images_.end()) return false;
  outW = it->second.width;
  outH = it->second.height;
  return true;
}

bool Gfx::getImageEdgeColor(const std::string& key, ColorRGBA& outColor, bool cropped) const {
  auto it = images_.find(key);
  if (it == images_.end()) return false;
  if (cropped && it->second.cropBox.valid && it->second.cropEdgeProfile.valid) {
    outColor = it->second.cropEdgeProfile.avg;
    return true;
  }
  if (!it->second.hasEdgeColor) return false;
  outColor = it->second.edgeColor;
  return true;
}

bool Gfx::getImageEdgeProfile(const std::string& key, PageEdgeProfile& outProfile, bool cropped) const {
  auto it = images_.find(key);
  if (it == images_.end()) return false;
  if (cropped && it->second.cropBox.valid && it->second.cropEdgeProfile.valid) {
    outProfile = it->second.cropEdgeProfile;
    return true;
  }
  if (!it->second.edgeProfile.valid) return false;
  outProfile = it->second.edgeProfile;
  return true;
}

bool Gfx::getImageCropBox(const std::string& key, PageCropBox& outCrop) const {
  auto it = images_.find(key);
  if (it == images_.end() || !it->second.cropBox.valid) return false;
  outCrop = it->second.cropBox;
  return true;
}

void Gfx::renderBookCoverToFbo(const BookItem& book, NVGLUframebuffer* fb, int w, int h) {
  const float scale = 2.0f;
  const float lw = w / scale; // e.g. 132
  const float lh = h / scale; // e.g. 176

  nvgluBindFramebuffer(fb);
  glViewport(0, 0, w, h);
  glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
  nvgBeginFrame(vg_, lw, lh, scale);

  std::string thumbKey = "thumb:" + book.id;
  int thumbHandle = getImageHandle(thumbKey);

  // Base fallback bg
  nvgBeginPath(vg_);
  nvgRect(vg_, 0, 0, lw, lh);
  nvgFillColor(vg_, toNvg(book.fallbackStyle.bg));
  nvgFill(vg_);

  if (thumbHandle > 0) {
    int iw = 1, ih = 1;
    getImageSize(thumbKey, iw, ih);
    float s = std::max(lw / std::max(1, iw), lh / std::max(1, ih));
    float dw = iw * s;
    float dh = ih * s;
    float ox = (lw - dw) * 0.5f;
    float oy = (lh - dh) * 0.5f;
    NVGpaint p = nvgImagePattern(vg_, ox, oy, dw, dh, 0.0f, thumbHandle, 1.0f);
    nvgBeginPath(vg_);
    nvgRect(vg_, 0, 0, lw, lh);
    nvgFillPaint(vg_, p);
    nvgFill(vg_);
  } else {
    // 155deg linear gradient fallbackStyle.bg -> #0b0e14
    NVGpaint bg = nvgLinearGradient(vg_, 0, 0, lw * 0.5f, lh,
                                    toNvg(book.fallbackStyle.bg),
                                    nvgRGBA(0x0b, 0x0e, 0x14, 255));
    nvgBeginPath(vg_);
    nvgRect(vg_, 0, 0, lw, lh);
    nvgFillPaint(vg_, bg);
    nvgFill(vg_);

    // Minimalist embossed geometric emblem (viewBox 120x160 scaled to lw x lh, alpha 0.35)
    nvgSave(vg_);
    float sx = lw / 120.0f;
    float sy = lh / 160.0f;
    nvgScale(vg_, sx, sy);
    NVGcolor accent35 = toNvg(book.fallbackStyle.accent, 0.35f);
    nvgStrokeColor(vg_, accent35);
    nvgFillColor(vg_, accent35);
    switch (book.fallbackStyle.motif) {
      case FallbackMotif::Crimson:
        nvgBeginPath(vg_);
        nvgCircle(vg_, 88, 44, 34);
        nvgStrokeWidth(vg_, 1.4f);
        nvgStroke(vg_);
        nvgBeginPath(vg_);
        nvgMoveTo(vg_, 18, 122);
        nvgLineTo(vg_, 102, 122);
        nvgStrokeWidth(vg_, 1.0f);
        nvgStroke(vg_);
        break;
      case FallbackMotif::Sky: {
        // Dashed circle approximation
        nvgStrokeWidth(vg_, 1.2f);
        for (int i = 0; i < 36; ++i) {
          float a0 = (i / 36.0f) * NVG_PI * 2.0f;
          float a1 = a0 + (NVG_PI * 2.0f / 72.0f);
          nvgBeginPath(vg_);
          nvgArc(vg_, 60, 70, 34, a0, a1, NVG_CW);
          nvgStroke(vg_);
        }
        nvgBeginPath(vg_);
        nvgCircle(vg_, 60, 70, 18);
        nvgStrokeWidth(vg_, 1.0f);
        nvgStroke(vg_);
        break;
      }
      case FallbackMotif::Autumn:
        nvgBeginPath(vg_);
        nvgMoveTo(vg_, 15, 110);
        nvgQuadTo(vg_, 60, 65, 105, 110);
        nvgStrokeWidth(vg_, 1.5f);
        nvgStroke(vg_);
        nvgBeginPath(vg_);
        nvgCircle(vg_, 76, 46, 18);
        nvgFillColor(vg_, toNvg(book.fallbackStyle.accent, 0.35f * 0.24f));
        nvgFill(vg_);
        break;
      case FallbackMotif::Zen:
      case FallbackMotif::River:
        nvgBeginPath(vg_);
        nvgRect(vg_, 18, 20, 84, 120);
        nvgStrokeColor(vg_, toNvg(book.fallbackStyle.accent, 0.35f * 0.65f));
        nvgStrokeWidth(vg_, 1.0f);
        nvgStroke(vg_);
        nvgBeginPath(vg_);
        nvgCircle(vg_, 60, 78, 22);
        nvgStrokeColor(vg_, accent35);
        nvgStrokeWidth(vg_, 1.2f);
        nvgStroke(vg_);
        break;
    }
    nvgRestore(vg_);

    // Padding p-3 = 12px
    const float pad = 12.0f;
    nvgFontFace(vg_, "sans-medium");
    nvgFontSize(vg_, 9.0f);
    nvgFillColor(vg_, nvgRGBA(255, 255, 255, 140));
    nvgTextAlign(vg_, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
    nvgText(vg_, pad, pad, formatLabel(book.format), nullptr);

    // Centered display title (line-clamp-3)
    nvgFontFace(vg_, "display-bold");
    nvgFontSize(vg_, 12.0f);
    nvgFillColor(vg_, nvgRGBA(255, 255, 255, 242));
    auto lines = wrapTextLines(vg_, book.title, lw - pad * 2.0f);
    if (lines.size() > 3) {
      lines.resize(3);
      lines[2] = truncateEllipsis(vg_, lines[2] + "...", lw - pad * 2.0f);
    }
    float lineH = 15.0f;
    float totalH = lines.size() * lineH;
    float startY = (lh - totalH) * 0.5f;
    for (size_t i = 0; i < lines.size(); ++i) {
      nvgText(vg_, pad, startY + i * lineH, lines[i].c_str(), nullptr);
    }

    // Accent bar bottom: h-0.5 (2px) w-7 (28px) rounded-full
    nvgBeginPath(vg_);
    nvgRoundedRect(vg_, pad, lh - pad - 2.0f, 28.0f, 2.0f, 1.0f);
    nvgFillColor(vg_, toNvg(book.fallbackStyle.accent));
    nvgFill(vg_);
  }

  // Book spine crease: inset-y-0 left-0 w-2 (8px): black/55 -> white/15 -> transparent
  NVGpaint spine1 = nvgLinearGradient(vg_, 0, 0, 4.0f, 0,
                                      nvgRGBA(0, 0, 0, 140),
                                      nvgRGBA(255, 255, 255, 38));
  nvgBeginPath(vg_);
  nvgRect(vg_, 0, 0, 4.0f, lh);
  nvgFillPaint(vg_, spine1);
  nvgFill(vg_);

  NVGpaint spine2 = nvgLinearGradient(vg_, 4.0f, 0, 8.0f, 0,
                                      nvgRGBA(255, 255, 255, 38),
                                      nvgRGBA(255, 255, 255, 0));
  nvgBeginPath(vg_);
  nvgRect(vg_, 4.0f, 0, 4.0f, lh);
  nvgFillPaint(vg_, spine2);
  nvgFill(vg_);

  // Favorite star mark (top-1.5 right-1.5 -> 6px inset, 16x16 circle)
  if (book.favorite) {
    float cx = lw - 6.0f - 8.0f;
    float cy = 6.0f + 8.0f;
    nvgBeginPath(vg_);
    nvgCircle(vg_, cx, cy, 8.0f);
    nvgFillColor(vg_, nvgRGBA(0, 0, 0, 153));
    nvgFill(vg_);

    nvgBeginPath(vg_);
    const float outerR = 4.5f, innerR = 1.95f;
    for (int i = 0; i < 10; ++i) {
      float ang = -NVG_PI * 0.5f + i * (NVG_PI / 5.0f);
      float rad = (i % 2 == 0) ? outerR : innerR;
      float px = cx + std::cos(ang) * rad;
      float py = cy + 0.2f + std::sin(ang) * rad;
      if (i == 0) nvgMoveTo(vg_, px, py);
      else nvgLineTo(vg_, px, py);
    }
    nvgClosePath(vg_);
    nvgFillColor(vg_, nvgRGBA(252, 211, 77, 255));
    nvgFill(vg_);
  }

  nvgEndFrame(vg_);
  nvgluBindFramebuffer(nullptr);
}

GLuint Gfx::ensureBookCoverTexture(const BookItem& book) {
  bool hasThumb = (getImageHandle("thumb:" + book.id) > 0);
  auto it = coverFbos_.find(book.id);
  if (it != coverFbos_.end()) {
    if (it->second.hadThumb == hasThumb && it->second.hadFavorite == book.favorite && it->second.fb) {
      it->second.lastUsedTick = ++tick_;
      return it->second.fb->texture;
    }
    if (it->second.fb) nvgluDeleteFramebuffer(it->second.fb);
    coverFbos_.erase(it);
  }

  while (coverFbos_.size() >= 48) {
    auto oldest = coverFbos_.begin();
    for (auto jt = coverFbos_.begin(); jt != coverFbos_.end(); ++jt) {
      if (jt->second.lastUsedTick < oldest->second.lastUsedTick) oldest = jt;
    }
    if (oldest->second.fb) nvgluDeleteFramebuffer(oldest->second.fb);
    coverFbos_.erase(oldest);
  }

  const int fbW = 280;
  const int fbH = 374;
  NVGLUframebuffer* fb = nvgluCreateFramebuffer(vg_, fbW, fbH, NVG_IMAGE_FLIPY | NVG_IMAGE_PREMULTIPLIED);
  if (!fb) return 0;

  renderBookCoverToFbo(book, fb, fbW, fbH);
  coverFbos_[book.id] = {fb, hasThumb, book.favorite, ++tick_};
  return fb->texture;
}

int Gfx::ensureBookCoverImage(const BookItem& book) {
  ensureBookCoverTexture(book);
  auto it = coverFbos_.find(book.id);
  if (it != coverFbos_.end() && it->second.fb) {
    return it->second.fb->image;
  }
  return 0;
}

void Gfx::drawBookCards3D(const std::vector<CardDrawSpec>& cards,
                          float clipX,
                          float clipY,
                          float clipW,
                          float clipH) {
  if (cards.empty()) return;

  // Pre-build any missing cover textures BEFORE changing GL state
  std::vector<GLuint> coverTexs(cards.size(), 0);
  for (size_t i = 0; i < cards.size(); ++i) {
    if (cards[i].book) {
      coverTexs[i] = ensureBookCoverTexture(*cards[i].book);
    }
  }

  // Sort back-to-front by zOrder
  std::vector<size_t> order(cards.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
    return cards[a].zOrder < cards[b].zOrder;
  });

  glViewport(0, 0, fbWidth_, fbHeight_);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  const float scaleX = static_cast<float>(fbWidth_) / LOGICAL_W;
  const float scaleY = static_cast<float>(fbHeight_) / LOGICAL_H;
  bool useScissor = (clipX > 0.5f || clipY > 0.5f || clipW < LOGICAL_W - 0.5f || clipH < LOGICAL_H - 0.5f);
  if (useScissor) {
    glEnable(GL_SCISSOR_TEST);
    int sx = static_cast<int>(std::floor(clipX * scaleX));
    int sw = static_cast<int>(std::ceil(clipW * scaleX));
    int sh = static_cast<int>(std::ceil(clipH * scaleY));
    int sy = fbHeight_ - static_cast<int>(std::ceil((clipY + clipH) * scaleY));
    glScissor(sx, sy, std::max(0, sw), std::max(0, sh));
  } else {
    glDisable(GL_SCISSOR_TEST);
  }

  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

  const GLushort indices[6] = {0, 1, 2, 0, 2, 3};

  for (size_t idx : order) {
    const CardDrawSpec& c = cards[idx];
    GLuint tex = coverTexs[idx];
    if (!tex || !c.book || c.opacity <= 0.002f) continue;

    float hw = c.cardW * 0.5f;
    float hh = c.cardH * 0.5f;
    float ry = c.rotateYDeg * (NVG_PI / 180.0f);
    float rz = c.rotateZDeg * (NVG_PI / 180.0f);

    // 1. Optional Ambient / Drop Shadow Glow Quad behind card
    if (c.glowRadius > 0.5f && c.glowColor.a > 0) {
      float pad = c.glowRadius;
      float gx0 = -hw - pad;
      float gx1 = hw + pad;
      float gy0 = -hh - pad + c.glowOffsetY;
      float gy1 = hh + pad + c.glowOffsetY;
      float glowVerts[4][3] = {
        {gx0, gy0, 0.0f}, {gx1, gy0, 0.0f}, {gx1, gy1, 0.0f}, {gx0, gy1, 0.0f}
      };

      glUseProgram(glowProg_);
      glUniform2f(glGetUniformLocation(glowProg_, "uLogicalSize"), LOGICAL_W, LOGICAL_H);
      glUniform2f(glGetUniformLocation(glowProg_, "uPivotCenter"), c.centerX, c.centerY);
      glUniform3f(glGetUniformLocation(glowProg_, "uTranslate"), c.tx, c.ty, c.tz);
      glUniform1f(glGetUniformLocation(glowProg_, "uRotateY"), ry);
      glUniform1f(glGetUniformLocation(glowProg_, "uRotateZ"), rz);
      glUniform1f(glGetUniformLocation(glowProg_, "uScale"), c.scale);
      glUniform1f(glGetUniformLocation(glowProg_, "uPerspective"), c.perspective);
      glUniform1f(glGetUniformLocation(glowProg_, "uOriginX"), c.originX);
      glUniform2f(glGetUniformLocation(glowProg_, "uCardSize"), c.cardW, c.cardH);
      glUniform1f(glGetUniformLocation(glowProg_, "uRadius"), c.cornerRadius);
      glUniform1f(glGetUniformLocation(glowProg_, "uSpread"), c.glowRadius);
      glUniform1f(glGetUniformLocation(glowProg_, "uOffsetY"), c.glowOffsetY);
      glUniform4f(glGetUniformLocation(glowProg_, "uColor"),
                  c.glowColor.r / 255.0f,
                  c.glowColor.g / 255.0f,
                  c.glowColor.b / 255.0f,
                  (c.glowColor.a / 255.0f) * c.opacity);

      GLint pLoc = glGetAttribLocation(glowProg_, "aLocalPos");
      glEnableVertexAttribArray(pLoc);
      glVertexAttribPointer(pLoc, 3, GL_FLOAT, GL_FALSE, 0, glowVerts);
      glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
      glDisableVertexAttribArray(pLoc);
    }

    glUseProgram(cardProg_);
    glUniform2f(glGetUniformLocation(cardProg_, "uLogicalSize"), LOGICAL_W, LOGICAL_H);
    glUniform2f(glGetUniformLocation(cardProg_, "uPivotCenter"), c.centerX, c.centerY);
    glUniform3f(glGetUniformLocation(cardProg_, "uTranslate"), c.tx, c.ty, c.tz);
    glUniform1f(glGetUniformLocation(cardProg_, "uRotateY"), ry);
    glUniform1f(glGetUniformLocation(cardProg_, "uRotateZ"), rz);
    glUniform1f(glGetUniformLocation(cardProg_, "uScale"), c.scale);
    glUniform1f(glGetUniformLocation(cardProg_, "uPerspective"), c.perspective);
    glUniform1f(glGetUniformLocation(cardProg_, "uOriginX"), c.originX);
    glUniform2f(glGetUniformLocation(cardProg_, "uCardSize"), c.cardW, c.cardH);
    glUniform1f(glGetUniformLocation(cardProg_, "uRadius"), c.cornerRadius);
    glUniform1f(glGetUniformLocation(cardProg_, "uAlpha"), c.opacity);
    glUniform1f(glGetUniformLocation(cardProg_, "uBrightness"), c.brightness);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniform1i(glGetUniformLocation(cardProg_, "uTex"), 0);

    GLint posLoc = glGetAttribLocation(cardProg_, "aLocalPos");
    GLint uvLoc = glGetAttribLocation(cardProg_, "aTexCoord");
    glEnableVertexAttribArray(posLoc);
    glEnableVertexAttribArray(uvLoc);

    // 2. Reflection quad (drawn BEFORE main card or with same perspective plane)
    if (c.drawReflection && c.reflectionOpacity > 0.01f) {
      float reflTop = hh + 5.0f;
      float reflH = std::round(c.cardH * 0.48f);
      float rVerts[4][3] = {
        {-hw, reflTop, 0.0f},
        {hw, reflTop, 0.0f},
        {hw, reflTop + reflH, 0.0f},
        {-hw, reflTop + reflH, 0.0f}
      };
      float rUvs[4][2] = {
        {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}
      };
      glUniform1f(glGetUniformLocation(cardProg_, "uIsRefl"), 1.0f);
      glUniform1f(glGetUniformLocation(cardProg_, "uReflRatio"), 0.48f);
      glUniform1f(glGetUniformLocation(cardProg_, "uAlpha"), c.opacity * c.reflectionOpacity);
      glUniform1f(glGetUniformLocation(cardProg_, "uRingWidth"), 0.0f);
      glUniform1f(glGetUniformLocation(cardProg_, "uProgressPct"), -1.0f);

      glVertexAttribPointer(posLoc, 3, GL_FLOAT, GL_FALSE, 0, rVerts);
      glVertexAttribPointer(uvLoc, 2, GL_FLOAT, GL_FALSE, 0, rUvs);
      glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
    }

    // 3. Main Book Cover Quad (expand by ringWidth+1 so outer ring AA is never clipped)
    float ringExpand = c.ringInset ? 1.5f : (c.ringWidth + 1.5f);
    float mVerts[4][3] = {
      {-hw - ringExpand, -hh - ringExpand, 0.0f},
      {hw + ringExpand, -hh - ringExpand, 0.0f},
      {hw + ringExpand, hh + ringExpand, 0.0f},
      {-hw - ringExpand, hh + ringExpand, 0.0f}
    };
    float uPad = ringExpand / c.cardW;
    float vPad = ringExpand / c.cardH;
    // OpenGL FBO texture: v=1 is top of card, v=0 is bottom of card
    float mUvs[4][2] = {
      {0.0f - uPad, 1.0f + vPad},
      {1.0f + uPad, 1.0f + vPad},
      {1.0f + uPad, 0.0f - vPad},
      {0.0f - uPad, 0.0f - vPad}
    };

    float progPct = -1.0f;
    if (c.showProgress && c.book->currentPage > 0) {
      progPct = static_cast<float>(c.book->currentPage + 1) /
                static_cast<float>(std::max(1, c.book->totalPages));
    }
    ColorRGBA progCol = c.isSelected ? ColorRGBA{0x38, 0xbd, 0xf8, 255}
                                     : ColorRGBA{0xf5, 0x9e, 0x0b, 255};

    glUniform1f(glGetUniformLocation(cardProg_, "uIsRefl"), 0.0f);
    glUniform1f(glGetUniformLocation(cardProg_, "uAlpha"), c.opacity);
    glUniform1f(glGetUniformLocation(cardProg_, "uRingWidth"), c.ringWidth);
    glUniform1f(glGetUniformLocation(cardProg_, "uRingInset"), c.ringInset ? 1.0f : 0.0f);
    glUniform4f(glGetUniformLocation(cardProg_, "uRingColor"),
                c.ringColor.r / 255.0f,
                c.ringColor.g / 255.0f,
                c.ringColor.b / 255.0f,
                c.ringColor.a / 255.0f);
    glUniform1f(glGetUniformLocation(cardProg_, "uProgressPct"), progPct);
    glUniform4f(glGetUniformLocation(cardProg_, "uProgressColor"),
                progCol.r / 255.0f, progCol.g / 255.0f, progCol.b / 255.0f, 1.0f);

    glVertexAttribPointer(posLoc, 3, GL_FLOAT, GL_FALSE, 0, mVerts);
    glVertexAttribPointer(uvLoc, 2, GL_FLOAT, GL_FALSE, 0, mUvs);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);

    glDisableVertexAttribArray(posLoc);
    glDisableVertexAttribArray(uvLoc);
  }

  glDisable(GL_SCISSOR_TEST);
  glBindTexture(GL_TEXTURE_2D, 0);
  glUseProgram(0);
}

NVGLUframebuffer* Gfx::createOrResizeFbo(NVGLUframebuffer* oldFb, int w, int h, bool linearNearest) {
  w = std::max(1, w);
  h = std::max(1, h);
  if (oldFb) {
    // Check size by tracking externally or recreating when dimensions change
    nvgluDeleteFramebuffer(oldFb);
  }
  int flags = NVG_IMAGE_FLIPY | NVG_IMAGE_PREMULTIPLIED;
  if (linearNearest) flags |= NVG_IMAGE_NEAREST;
  return nvgluCreateFramebuffer(vg_, w, h, flags);
}

void Gfx::freeFbo(NVGLUframebuffer* fb) {
  if (fb) nvgluDeleteFramebuffer(fb);
}

void Gfx::drawTexturedQuad2D(GLuint tex,
                              float dstX,
                              float dstY,
                              float dstW,
                              float dstH,
                              float srcU0,
                              float srcV0,
                              float srcU1,
                              float srcV1,
                              float alpha) {
  if (!tex || alpha <= 0.001f) return;
  float x0 = (dstX / (LOGICAL_W * 0.5f)) - 1.0f;
  float x1 = ((dstX + dstW) / (LOGICAL_W * 0.5f)) - 1.0f;
  float y0 = 1.0f - (dstY / (LOGICAL_H * 0.5f));
  float y1 = 1.0f - ((dstY + dstH) / (LOGICAL_H * 0.5f));

  float verts[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
  float uvs[4][2] = {{srcU0, srcV1}, {srcU1, srcV1}, {srcU1, srcV0}, {srcU0, srcV0}};
  const GLushort indices[6] = {0, 1, 2, 0, 2, 3};

  glViewport(0, 0, fbWidth_, fbHeight_);
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glUseProgram(quadProg_);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, tex);
  glUniform1i(glGetUniformLocation(quadProg_, "uTex"), 0);
  glUniform1f(glGetUniformLocation(quadProg_, "uAlpha"), alpha);

  GLint pLoc = glGetAttribLocation(quadProg_, "aPos");
  GLint uvLoc = glGetAttribLocation(quadProg_, "aUV");
  glEnableVertexAttribArray(pLoc);
  glEnableVertexAttribArray(uvLoc);
  glVertexAttribPointer(pLoc, 2, GL_FLOAT, GL_FALSE, 0, verts);
  glVertexAttribPointer(uvLoc, 2, GL_FLOAT, GL_FALSE, 0, uvs);
  glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
  glDisableVertexAttribArray(pLoc);
  glDisableVertexAttribArray(uvLoc);
  glBindTexture(GL_TEXTURE_2D, 0);
  glUseProgram(0);
}

void Gfx::drawCurlMesh2D(GLuint tex,
                         const CurlMeshVertex* verts,
                         const uint16_t* indices,
                         int indexCount,
                         float spreadW,
                         float spreadH,
                         float virtualW,
                         float virtualH,
                         float areaCenterX,
                         float areaCenterY,
                         float zoom,
                         float rotDeg,
                         float clipTop,
                         float clipBot,
                         ColorRGBA sheetColor,
                         float texAlpha,
                         float globalAlpha) {
  if (!curlProg_ || !tex || !verts || !indices || indexCount <= 0 || globalAlpha <= 0.002f) return;

  glViewport(0, 0, fbWidth_, fbHeight_);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_STENCIL_TEST);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

  glUseProgram(curlProg_);
  glUniform2f(glGetUniformLocation(curlProg_, "uLogicalSize"), LOGICAL_W, LOGICAL_H);
  glUniform2f(glGetUniformLocation(curlProg_, "uVirtualSize"), virtualW, virtualH);
  glUniform2f(glGetUniformLocation(curlProg_, "uSpreadSize"), spreadW, spreadH);
  glUniform2f(glGetUniformLocation(curlProg_, "uAreaCenter"), areaCenterX, areaCenterY);
  glUniform1f(glGetUniformLocation(curlProg_, "uZoom"), zoom);
  glUniform1f(glGetUniformLocation(curlProg_, "uRotRad"), rotDeg * (NVG_PI / 180.0f));
  glUniform2f(glGetUniformLocation(curlProg_, "uClipY"), clipTop, clipBot);
  glUniform3f(glGetUniformLocation(curlProg_, "uSheetColor"),
              sheetColor.r / 255.0f, sheetColor.g / 255.0f, sheetColor.b / 255.0f);
  glUniform1f(glGetUniformLocation(curlProg_, "uTexAlpha"), texAlpha);
  glUniform1f(glGetUniformLocation(curlProg_, "uAlpha"), globalAlpha);

  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, tex);
  glUniform1i(glGetUniformLocation(curlProg_, "uTex"), 0);

  GLint posLoc = glGetAttribLocation(curlProg_, "aPos");
  GLint uvLoc = glGetAttribLocation(curlProg_, "aUV");
  glEnableVertexAttribArray(posLoc);
  glEnableVertexAttribArray(uvLoc);
  glVertexAttribPointer(posLoc, 2, GL_FLOAT, GL_FALSE, sizeof(CurlMeshVertex), &verts[0].x);
  glVertexAttribPointer(uvLoc, 2, GL_FLOAT, GL_FALSE, sizeof(CurlMeshVertex), &verts[0].u);
  glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_SHORT, indices);

  glDisableVertexAttribArray(posLoc);
  glDisableVertexAttribArray(uvLoc);
  glBindTexture(GL_TEXTURE_2D, 0);
  glUseProgram(0);
}

void Gfx::setUiDisplayAdjust(int brightness, int tone) {
  uiBrightness_ = std::clamp(brightness, 60, 160);
  uiTone_ = std::clamp(tone, -50, 50);
}

NVGcolor Gfx::ui(NVGcolor c) const {
  if (uiBrightness_ == 100 && uiTone_ == 0) return c;

  float r = std::clamp(c.r, 0.0f, 1.0f);
  float g = std::clamp(c.g, 0.0f, 1.0f);
  float b = std::clamp(c.b, 0.0f, 1.0f);

  if (uiBrightness_ > 100) {
    float bNorm = static_cast<float>(uiBrightness_ - 100) / 60.0f;
    float gamma = 1.0f / (1.0f + 0.85f * bNorm);
    auto lift = [&](float v) {
      if (v <= 0.0005f) return 0.0f;
      return std::clamp(std::pow(v, gamma), 0.0f, 1.0f);
    };
    r = lift(r);
    g = lift(g);
    b = lift(b);
  } else if (uiBrightness_ < 100) {
    float k = static_cast<float>(uiBrightness_) / 100.0f;
    float gamma = 1.0f + (1.0f - k) * 0.75f;
    float gain = 0.35f + 0.65f * k;
    auto dim = [&](float v) {
      if (v <= 0.0005f) return 0.0f;
      return std::clamp(std::pow(v, gamma) * gain, 0.0f, 1.0f);
    };
    r = dim(r);
    g = dim(g);
    b = dim(b);
  }

  if (uiTone_ > 0) {
    float t = static_cast<float>(uiTone_) / 50.0f;
    r = std::clamp(r * (1.0f + 0.18f * t), 0.0f, 1.0f);
    g = std::clamp(g * (1.0f + 0.03f * t), 0.0f, 1.0f);
    b = std::clamp(b * (1.0f - 0.34f * t), 0.0f, 1.0f);
  } else if (uiTone_ < 0) {
    float t = static_cast<float>(-uiTone_) / 50.0f;
    r = std::clamp(r * (1.0f - 0.26f * t), 0.0f, 1.0f);
    g = std::clamp(g * (1.0f - 0.02f * t), 0.0f, 1.0f);
    b = std::clamp(b * (1.0f + 0.24f * t), 0.0f, 1.0f);
  }

  return nvgRGBAf(r, g, b, c.a);
}

NVGcolor Gfx::ui(uint8_t r, uint8_t g, uint8_t b, uint8_t a) const {
  return ui(nvgRGBA(r, g, b, a));
}

NVGcolor Gfx::ui(ColorRGBA c, float alphaMul) const {
  return ui(toNvg(c, alphaMul));
}

NVGcolor Gfx::toNvg(ColorRGBA c, float alphaMul) {
  uint8_t a = static_cast<uint8_t>(std::max(0.0f, std::min(255.0f, c.a * alphaMul)));
  return nvgRGBA(c.r, c.g, c.b, a);
}

float Gfx::cubicBezier(float t, float x1, float y1, float x2, float y2) {
  t = std::max(0.0f, std::min(1.0f, t));
  if (t <= 0.0f) return 0.0f;
  if (t >= 1.0f) return 1.0f;
  auto sampleX = [&](float u) {
    float inv = 1.0f - u;
    return 3.0f * inv * inv * u * x1 + 3.0f * inv * u * u * x2 + u * u * u;
  };
  auto sampleY = [&](float u) {
    float inv = 1.0f - u;
    return 3.0f * inv * inv * u * y1 + 3.0f * inv * u * u * y2 + u * u * u;
  };
  auto slopeX = [&](float u) {
    float inv = 1.0f - u;
    return 3.0f * inv * inv * x1 + 6.0f * inv * u * (x2 - x1) + 3.0f * u * u * (1.0f - x2);
  };
  float u = t;
  for (int i = 0; i < 6; ++i) {
    float err = sampleX(u) - t;
    if (std::fabs(err) < 1e-4f) break;
    float d = slopeX(u);
    if (std::fabs(d) < 1e-5f) break;
    u = std::max(0.0f, std::min(1.0f, u - err / d));
  }
  return sampleY(u);
}

float Gfx::easeOut(float t) {
  t = std::max(0.0f, std::min(1.0f, t));
  return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
}

float Gfx::easeInOutSine(float t) {
  t = std::max(0.0f, std::min(1.0f, t));
  return 0.5f - 0.5f * std::cos(NVG_PI * t);
}

void Gfx::drawFlushRect(NVGcontext* vg,
                        float x,
                        float y,
                        float w,
                        float h,
                        float r,
                        NVGcolor fill,
                        NVGcolor ring,
                        float ringWidth,
                        bool ringInset) {
  if (fill.a > 0.0f) {
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillColor(vg, fill);
    nvgFill(vg);
  }
  if (ringWidth > 0.01f && ring.a > 0.0f) {
    float off = ringInset ? (ringWidth * 0.5f) : -(ringWidth * 0.5f);
    float rx = x + off;
    float ry = y + off;
    float rw = w - off * 2.0f;
    float rh = h - off * 2.0f;
    float rr = std::max(0.0f, r - off);
    nvgBeginPath(vg);
    nvgRoundedRect(vg, rx, ry, rw, rh, rr);
    nvgStrokeColor(vg, ring);
    nvgStrokeWidth(vg, ringWidth);
    nvgStroke(vg);
  }
}

std::vector<std::string> Gfx::wrapTextLines(NVGcontext* vg,
                                            const std::string& text,
                                            float maxWidth) {
  std::vector<std::string> lines;
  std::istringstream iss(text);
  std::string word;
  std::string current;

  while (iss >> word) {
    std::string test = current.empty() ? word : (current + " " + word);
    float bounds[4];
    nvgTextBounds(vg, 0, 0, test.c_str(), nullptr, bounds);
    float w = bounds[2] - bounds[0];
    if (w <= maxWidth || current.empty()) {
      current = std::move(test);
    } else {
      lines.push_back(std::move(current));
      current = std::move(word);
    }
  }
  if (!current.empty()) lines.push_back(std::move(current));
  return lines;
}

std::string Gfx::truncateEllipsis(NVGcontext* vg,
                                  const std::string& text,
                                  float maxWidth) {
  float bounds[4];
  nvgTextBounds(vg, 0, 0, text.c_str(), nullptr, bounds);
  if (bounds[2] - bounds[0] <= maxWidth) return text;

  // Binary / step shrink on UTF-8 codepoints
  std::vector<size_t> charStarts;
  for (size_t i = 0; i < text.size();) {
    charStarts.push_back(i);
    unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) i += 1;
    else if ((c >> 5) == 0x6) i += 2;
    else if ((c >> 4) == 0xE) i += 3;
    else i += 4;
  }
  int lo = 0;
  int hi = static_cast<int>(charStarts.size());
  while (lo < hi) {
    int mid = (lo + hi + 1) / 2;
    std::string sub = text.substr(0, mid < static_cast<int>(charStarts.size()) ? charStarts[mid] : text.size()) + "…";
    nvgTextBounds(vg, 0, 0, sub.c_str(), nullptr, bounds);
    if (bounds[2] - bounds[0] <= maxWidth) lo = mid;
    else hi = mid - 1;
  }
  if (lo <= 0) return "…";
  return text.substr(0, lo < static_cast<int>(charStarts.size()) ? charStarts[lo] : text.size()) + "…";
}

void Gfx::drawTextTruncated(NVGcontext* vg,
                            float x,
                            float y,
                            float maxWidth,
                            const std::string& text) {
  std::string t = truncateEllipsis(vg, text, maxWidth);
  nvgText(vg, x, y, t.c_str(), nullptr);
}

std::string Gfx::makeTextLayoutSig(const AppSettings& settings, bool showHud) {
  bool isPortrait = (settings.rotation == 90 || settings.rotation == 270);
  char buf[96];
  std::snprintf(buf, sizeof(buf), "%d|%.2f|%d|%d|%d|%d",
                settings.fontSize,
                settings.lineHeight,
                settings.fontSerif ? 1 : 0,
                settings.twoPageSpread ? 1 : 0,
                isPortrait ? 1 : 0,
                showHud ? 1 : 0);
  return std::string(buf);
}

int Gfx::pageForCharOffset(const std::vector<BookPage>& pages, size_t targetOffset) {
  if (pages.empty()) return 0;
  auto it = std::upper_bound(pages.begin(), pages.end(), targetOffset,
                             [](size_t off, const BookPage& pg) {
                               return off < pg.startCharOffset;
                             });
  if (it == pages.begin()) return 0;
  return static_cast<int>((it - pages.begin()) - 1);
}

bool Gfx::reflowTextBook(BookItem& book, const AppSettings& settings, bool showHud) {
  if (!vg_) return false;
  if (book.format != BookFormat::EPUB && book.format != BookFormat::TXT) return false;
  if (book.textChapters.empty()) return false;

  std::string targetSig = makeTextLayoutSig(settings, showHud);
  if (book.textLayoutSig == targetSig && !book.pages.empty()) {
    return false;
  }

  // Capture reading & bookmark anchors BEFORE re-paginating
  bool useCharAnchor = false;
  size_t charAnchor = 0;
  bool useRatio = false;
  double ratio = 0.0;
  int exactPageHint = -1;
  std::vector<size_t> bmCharAnchors;
  std::vector<double> bmRatios;

  if (book.hasSavedCharOffset) {
    charAnchor = book.savedCharOffset;
    useCharAnchor = true;
  } else if (!book.textLayoutSig.empty() && !book.pages.empty()) {
    int oldTot = static_cast<int>(book.pages.size());
    int safeCur = std::clamp(book.currentPage, 0, oldTot - 1);
    charAnchor = book.pages[safeCur].startCharOffset;
    useCharAnchor = true;
  } else if (book.currentPage > 0) {
    if (book.savedTotalPages > 1) {
      exactPageHint = book.currentPage;
      ratio = std::clamp(static_cast<double>(book.currentPage) /
                             static_cast<double>(book.savedTotalPages - 1),
                         0.0, 1.0);
      useRatio = true;
    } else {
      int estOld = std::max(1, static_cast<int>(book.pages.size()));
      ratio = (estOld > 1) ? std::clamp(static_cast<double>(book.currentPage) /
                                            static_cast<double>(estOld - 1),
                                        0.0, 1.0)
                           : 0.0;
      useRatio = true;
    }
  }

  if (book.bookmarkOffsets.empty() && !book.bookmarks.empty()) {
    if (!book.textLayoutSig.empty() && !book.pages.empty()) {
      int oldTot = static_cast<int>(book.pages.size());
      bmCharAnchors.reserve(book.bookmarks.size());
      for (int bm : book.bookmarks) {
        int bs = std::clamp(bm, 0, oldTot - 1);
        bmCharAnchors.push_back(book.pages[bs].startCharOffset);
      }
    } else {
      int denom = std::max(1, (book.savedTotalPages > 1
                                   ? book.savedTotalPages
                                   : std::max(1, static_cast<int>(book.pages.size()))) -
                                  1);
      bmRatios.reserve(book.bookmarks.size());
      for (int bm : book.bookmarks) {
        bmRatios.push_back(std::clamp(static_cast<double>(bm) / static_cast<double>(denom), 0.0, 1.0));
      }
    }
  }

  auto utf8Count = [](const std::string& s) -> size_t {
    size_t c = 0;
    for (unsigned char ch : s) {
      if ((ch & 0xC0) != 0x80) ++c;
    }
    return c;
  };

  auto extractFirstUtf8 = [](const std::string& s, std::string& outRest) -> std::string {
    if (s.empty()) {
      outRest.clear();
      return "";
    }
    unsigned char c = static_cast<unsigned char>(s[0]);
    size_t len = 1;
    if (c < 0x80) len = 1;
    else if ((c >> 5) == 0x6) len = 2;
    else if ((c >> 4) == 0xE) len = 3;
    else len = 4;
    len = std::min(len, s.size());
    outRest = s.substr(len);
    return s.substr(0, len);
  };

  auto splitTokenForWidth = [&](const std::string& tok, float maxW, std::string& outHead, std::string& outTail) {
    std::vector<size_t> starts;
    for (size_t i = 0; i < tok.size();) {
      starts.push_back(i);
      unsigned char c = static_cast<unsigned char>(tok[i]);
      if (c < 0x80) i += 1;
      else if ((c >> 5) == 0x6) i += 2;
      else if ((c >> 4) == 0xE) i += 3;
      else i += 4;
    }
    if (starts.size() <= 1) {
      outHead = tok;
      outTail.clear();
      return;
    }
    int lo = 1;
    int hi = static_cast<int>(starts.size());
    while (lo < hi) {
      int mid = (lo + hi + 1) / 2;
      size_t endByte = (mid < static_cast<int>(starts.size())) ? starts[mid] : tok.size();
      std::string sub = tok.substr(0, endByte);
      float wb[4]{};
      float adv = nvgTextBounds(vg_, 0, 0, sub.c_str(), nullptr, wb);
      if (std::max(adv, wb[2] - wb[0]) <= maxW) lo = mid;
      else hi = mid - 1;
    }
    size_t cutByte = (lo < static_cast<int>(starts.size())) ? starts[lo] : tok.size();
    outHead = tok.substr(0, cutByte);
    outTail = tok.substr(cutByte);
  };

  bool isPortrait = (settings.rotation == 90 || settings.rotation == 270);
  float virtualW = isPortrait ? LOGICAL_H : LOGICAL_W;
  float virtualH = isPortrait ? LOGICAL_W : LOGICAL_H;
  float spreadH = std::max(40.0f, virtualH - (showHud ? 84.0f : 0.0f));
  const char* bodyFont = settings.fontSerif ? "serif" : "sans";

  struct SlotLayout {
    float w;
    float h;
    bool compactVertical;
    float px;
    float py;
    float contentW;
    float effFontSize;
    float lineH;
    float maxTextY;
    float paraGap;
  };
  auto getSlot = [&](int pageIdx) -> SlotLayout {
    bool twoUpSlot = settings.twoPageSpread && (pageIdx > 0);
    bool compactVertical = twoUpSlot && isPortrait;
    float w = twoUpSlot ? (isPortrait ? virtualW : virtualW * 0.5f) : std::min(780.0f, virtualW);
    float h = compactVertical ? (spreadH * 0.5f) : spreadH;
    float px = compactVertical ? 20.0f : 24.0f;
    float py = compactVertical ? 12.0f : 16.0f;
    float contentW = std::max(40.0f, w - px * 2.0f);
    float effFontSize = settings.fontSize *
                        (compactVertical ? 0.82f : (settings.twoPageSpread && !isPortrait ? 0.86f : 0.96f)) *
                        (showHud ? 0.92f : 1.0f);
    float lineH = effFontSize * (compactVertical ? std::min(1.48f, settings.lineHeight) : settings.lineHeight);
    float maxTextY = h - 30.0f;
    float paraGap = compactVertical ? 5.0f : 10.0f;
    return {w, h, compactVertical, px, py, contentW, effFontSize, lineH, maxTextY, paraGap};
  };

  float cachedEffFontSize = -1.0f;
  float cachedSpaceW = 4.0f;
  std::unordered_map<std::string, float> wordWCache;

  auto ensureMetricFont = [&](float effFontSize) {
    nvgFontFace(vg_, bodyFont);
    nvgFontSize(vg_, effFontSize);
    if (std::fabs(cachedEffFontSize - effFontSize) > 0.001f) {
      cachedEffFontSize = effFontSize;
      wordWCache.clear();
      float wAB = nvgTextBounds(vg_, 0, 0, "ab", nullptr, nullptr);
      float wASB = nvgTextBounds(vg_, 0, 0, "a b", nullptr, nullptr);
      cachedSpaceW = std::max(effFontSize * 0.18f, wASB - wAB);
    }
  };

  auto measureWord = [&](const std::string& w) -> float {
    auto it = wordWCache.find(w);
    if (it != wordWCache.end()) return it->second;
    float wb[4]{};
    float adv = nvgTextBounds(vg_, 0, 0, w.c_str(), nullptr, wb);
    float width = std::max(adv, wb[2] - wb[0]);
    wordWCache.emplace(w, width);
    return width;
  };

  struct TokenPiece {
    std::string text;
    size_t trailingChars = 1;
  };

  std::vector<BookPage> outPages;
  size_t globalCharCursor = 0;

  for (const auto& chap : book.textChapters) {
    if (chap.blocks.empty() && chap.paragraphs.empty() && chap.heading.empty()) continue;

    std::vector<TextContentBlock> fallbackBlocks;
    const std::vector<TextContentBlock>* blockList = &chap.blocks;
    if (chap.blocks.empty() && !chap.paragraphs.empty()) {
      fallbackBlocks.reserve(chap.paragraphs.size());
      for (const auto& p : chap.paragraphs) {
        fallbackBlocks.push_back({false, p, ""});
      }
      blockList = &fallbackBlocks;
    }

    bool pendingHeading = !chap.heading.empty();
    bool hasOpenTextPage = false;
    bool isFirstTextPara = true;
    bool emittedAnyInChapter = false;
    BookPage curPage;
    SlotLayout slot{};
    float curY = 0.0f;

    auto beginTextPage = [&](bool withHeading) {
      int pageIdx = static_cast<int>(outPages.size());
      slot = getSlot(pageIdx);
      curPage = BookPage{};
      curPage.chapter = chap.chapterTitle;
      curPage.startCharOffset = globalCharCursor;
      curY = slot.py + 26.0f;
      if (withHeading && !chap.heading.empty()) {
        curPage.heading = chap.heading;
        nvgFontFace(vg_, "display");
        nvgFontSize(vg_, slot.compactVertical ? 14.0f : 16.0f);
        auto hLines = wrapTextLines(vg_, chap.heading, slot.contentW);
        curY += static_cast<float>(hLines.size()) * (slot.compactVertical ? 19.0f : 22.0f);
        curY += slot.compactVertical ? 4.0f : 8.0f;
        globalCharCursor += utf8Count(chap.heading) + 1;
        pendingHeading = false;
      }
      ensureMetricFont(slot.effFontSize);
      hasOpenTextPage = true;
    };

    auto flushOpenTextPage = [&]() {
      if (hasOpenTextPage && (!curPage.laidOutParas.empty() || !curPage.heading.empty())) {
        outPages.push_back(std::move(curPage));
        emittedAnyInChapter = true;
      }
      curPage = BookPage{};
      hasOpenTextPage = false;
    };

    auto flushCurrentPage = [&]() {
      flushOpenTextPage();
      beginTextPage(false);
    };

    for (const auto& blk : *blockList) {
      if (blk.isImage) {
        if (blk.imageKey.empty()) continue;
        flushOpenTextPage();
        BookPage imgPg;
        imgPg.chapter = chap.chapterTitle;
        imgPg.isImagePage = true;
        imgPg.imageKey = blk.imageKey;
        imgPg.startCharOffset = globalCharCursor;
        globalCharCursor += 1;
        outPages.push_back(std::move(imgPg));
        emittedAnyInChapter = true;
        continue;
      }

      const std::string& para = blk.text;
      if (para.empty()) continue;

      std::vector<TokenPiece> origTokens;
      {
        std::istringstream wiss(para);
        std::string w;
        while (wiss >> w) origTokens.push_back({std::move(w), 1});
      }
      if (origTokens.empty()) continue;

      if (!hasOpenTextPage) {
        beginTextPage(pendingHeading);
      }

      // Break page cleanly BEFORE extracting Drop Cap so tall headings never lose the first char
      int availBeforePara = static_cast<int>(
          std::floor((slot.maxTextY - curY - 0.5f) / std::max(1.0f, slot.lineH)));
      if (availBeforePara <= 0 &&
          (!curPage.laidOutParas.empty() || !curPage.heading.empty())) {
        flushCurrentPage();
      }

      bool hasDropCap = (isFirstTextPara && !curPage.heading.empty() &&
                         !slot.compactVertical && utf8Count(para) > 1);
      isFirstTextPara = false;

      std::string dropChar;
      bool dropNeedsSpace = false;
      size_t dropCharLen = 0;
      std::vector<TokenPiece> words;
      if (hasDropCap) {
        std::string restText;
        dropChar = extractFirstUtf8(para, restText);
        if (!restText.empty()) {
          dropNeedsSpace = (restText[0] == ' ' || restText[0] == '\t' ||
                            restText[0] == '\n' || restText[0] == '\r');
          std::istringstream wiss(restText);
          std::string w;
          while (wiss >> w) words.push_back({std::move(w), 1});
        }
        if (words.empty()) {
          hasDropCap = false;
          dropChar.clear();
          dropNeedsSpace = false;
          words = std::move(origTokens);
        } else {
          dropCharLen = utf8Count(dropChar) + (dropNeedsSpace ? 1 : 0);
        }
      } else {
        words = std::move(origTokens);
      }

      size_t wordCursor = 0;
      bool dropPending = hasDropCap;

      while (wordCursor < words.size()) {
        int availLines = static_cast<int>(std::floor((slot.maxTextY - curY - 0.5f) / std::max(1.0f, slot.lineH)));
        if (availLines <= 0) {
          if (!curPage.laidOutParas.empty() || !curPage.heading.empty()) {
            flushCurrentPage();
            availLines = static_cast<int>(std::floor((slot.maxTextY - curY - 0.5f) / std::max(1.0f, slot.lineH)));
          }
          if (availLines <= 0) availLines = 1;
          if (curPage.heading.empty() && dropPending) {
            if (dropNeedsSpace) {
              words.insert(words.begin() + static_cast<std::ptrdiff_t>(wordCursor), {dropChar, 1});
            } else if (wordCursor < words.size()) {
              words[wordCursor].text = dropChar + words[wordCursor].text;
            } else {
              words.push_back({dropChar, 1});
            }
            dropPending = false;
            dropChar.clear();
            dropNeedsSpace = false;
            dropCharLen = 0;
          }
        }

        float firstLineMaxW = slot.contentW;
        if (dropPending) {
          float capSize = std::round(slot.effFontSize * 1.65f);
          nvgFontFace(vg_, "display-bold");
          nvgFontSize(vg_, capSize);
          float cb[4]{};
          nvgTextBounds(vg_, 0, 0, dropChar.c_str(), nullptr, cb);
          float capW = (cb[2] - cb[0]) + 4.0f;
          firstLineMaxW = std::max(40.0f, slot.contentW - capW);
          ensureMetricFont(slot.effFontSize);
        } else {
          ensureMetricFont(slot.effFontSize);
        }

        BookParaLine slice;
        slice.hasDropCap = dropPending;
        if (dropPending) slice.dropCapChar = dropChar;

        size_t sliceChars = dropPending ? dropCharLen : 0;

        int lineCount = 0;
        while (lineCount < availLines && wordCursor < words.size()) {
          float lineMaxW = (dropPending && lineCount == 0) ? firstLineMaxW : slot.contentW;
          std::string lineStr;
          float lineW = 0.0f;

          while (wordCursor < words.size()) {
            const std::string& w = words[wordCursor].text;
            float wW = measureWord(w);
            if (lineStr.empty()) {
              if (wW > lineMaxW) {
                std::string head, tail;
                splitTokenForWidth(w, lineMaxW, head, tail);
                sliceChars += utf8Count(head);
                lineStr = std::move(head);
                if (!tail.empty()) {
                  words[wordCursor].text = std::move(tail);
                } else {
                  sliceChars += words[wordCursor].trailingChars;
                  ++wordCursor;
                }
                break;
              }
              lineStr = w;
              lineW = wW;
              sliceChars += utf8Count(w) + words[wordCursor].trailingChars;
              ++wordCursor;
            } else {
              float nextW = lineW + cachedSpaceW + wW;
              if (nextW <= lineMaxW) {
                lineStr.push_back(' ');
                lineStr += w;
                lineW = nextW;
                sliceChars += utf8Count(w) + words[wordCursor].trailingChars;
                ++wordCursor;
              } else {
                break;
              }
            }
          }
          if (!lineStr.empty()) {
            slice.lines.push_back(std::move(lineStr));
            ++lineCount;
          } else {
            break;
          }
        }

        if (slice.lines.empty()) break;

        slice.continuesAfter = (wordCursor < words.size());
        dropPending = false;

        std::string plainText;
        if (slice.hasDropCap && !slice.dropCapChar.empty()) {
          plainText = slice.dropCapChar;
        }
        for (size_t li = 0; li < slice.lines.size(); ++li) {
          if (!plainText.empty() && (!(slice.hasDropCap && li == 0) || dropNeedsSpace)) {
            plainText.push_back(' ');
          }
          plainText += slice.lines[li];
        }
        globalCharCursor += sliceChars;

        curY += static_cast<float>(slice.lines.size()) * slot.lineH;
        if (!slice.continuesAfter) {
          curY += slot.paraGap;
        }

        bool needNextPage = slice.continuesAfter;
        curPage.paragraphs.push_back(std::move(plainText));
        curPage.laidOutParas.push_back(std::move(slice));

        if (needNextPage) {
          flushCurrentPage();
        }
      }
    }

    flushOpenTextPage();
    if (!emittedAnyInChapter && pendingHeading) {
      beginTextPage(true);
      flushOpenTextPage();
    }
  }

  if (outPages.empty()) {
    BookPage fallback;
    fallback.chapter = book.title;
    fallback.paragraphs = {"Không tìm thấy nội dung văn bản."};
    outPages.push_back(std::move(fallback));
  }

  int newTotal = std::max(1, static_cast<int>(outPages.size()));

  int nextCur = 0;
  if (useCharAnchor) {
    nextCur = pageForCharOffset(outPages, charAnchor);
  } else if (exactPageHint >= 0 && book.savedTotalPages == newTotal) {
    nextCur = std::clamp(exactPageHint, 0, newTotal - 1);
  } else if (useRatio) {
    nextCur = std::clamp(static_cast<int>(std::llround(ratio * std::max(0, newTotal - 1))),
                         0, newTotal - 1);
  }

  if (settings.twoPageSpread && nextCur > 0) {
    nextCur = ((nextCur - 1) / 2) * 2 + 1;
  }
  nextCur = std::clamp(nextCur, 0, newTotal - 1);

  if (!book.bookmarkOffsets.empty()) {
    std::sort(book.bookmarkOffsets.begin(), book.bookmarkOffsets.end());
    for (size_t& off : book.bookmarkOffsets) {
      if (off > globalCharCursor) off = globalCharCursor;
    }
    book.bookmarkOffsets.erase(std::unique(book.bookmarkOffsets.begin(), book.bookmarkOffsets.end()),
                               book.bookmarkOffsets.end());
    std::vector<int> mapped;
    mapped.reserve(book.bookmarkOffsets.size());
    for (size_t off : book.bookmarkOffsets) {
      mapped.push_back(std::clamp(pageForCharOffset(outPages, off), 0, newTotal - 1));
    }
    std::sort(mapped.begin(), mapped.end());
    mapped.erase(std::unique(mapped.begin(), mapped.end()), mapped.end());
    book.bookmarks = std::move(mapped);
  } else if (!book.bookmarks.empty()) {
    std::vector<int> mapped;
    if (!bmCharAnchors.empty() && bmCharAnchors.size() == book.bookmarks.size()) {
      mapped.reserve(bmCharAnchors.size());
      for (size_t off : bmCharAnchors) {
        mapped.push_back(std::clamp(pageForCharOffset(outPages, off), 0, newTotal - 1));
      }
    } else if (!bmRatios.empty()) {
      if (book.savedTotalPages == newTotal) {
        for (int bm : book.bookmarks) {
          mapped.push_back(std::clamp(bm, 0, newTotal - 1));
        }
      } else {
        mapped.reserve(bmRatios.size());
        for (double r : bmRatios) {
          mapped.push_back(std::clamp(static_cast<int>(std::llround(r * std::max(0, newTotal - 1))),
                                      0, newTotal - 1));
        }
      }
    }
    std::sort(mapped.begin(), mapped.end());
    mapped.erase(std::unique(mapped.begin(), mapped.end()), mapped.end());
    book.bookmarks = std::move(mapped);
    book.bookmarkOffsets.clear();
    book.bookmarkOffsets.reserve(book.bookmarks.size());
    for (int bm : book.bookmarks) {
      book.bookmarkOffsets.push_back(outPages[std::clamp(bm, 0, newTotal - 1)].startCharOffset);
    }
  }

  book.pages = std::move(outPages);
  book.totalPages = newTotal;
  book.savedTotalPages = newTotal;
  book.currentPage = nextCur;
  if (!book.hasSavedCharOffset) {
    book.savedCharOffset = book.pages[nextCur].startCharOffset;
    book.hasSavedCharOffset = true;
  } else if (book.savedCharOffset > globalCharCursor) {
    book.savedCharOffset = globalCharCursor;
  }
  book.textLayoutSig = std::move(targetSig);
  book.pagesLoaded = true;
  return true;
}

} // namespace cozy
