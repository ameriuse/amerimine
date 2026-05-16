// On-screen touch keyboard implementation.
// Originally authored for SmartCAN Pro by Ameriuse; ported into AmeriMine
// (GPL-3) with permission of the author.

#include "keyboard.h"

#include <string.h>

namespace {
constexpr const char* kLowerRows[3] = {
  "qwertyuiop",
  "asdfghjkl.",
  "zxcvbnm_-@",
};
constexpr const char* kUpperRows[3] = {
  "QWERTYUIOP",
  "ASDFGHJKL.",
  "ZXCVBNM_-@",
};
constexpr const char* kNumberRows[3] = {
  "1234567890",
  "-_/.:,;!?@",
  "$&()[]{}+=",
};
constexpr const char* kSymbolRows[3] = {
  "!@#$%^&*()",
  "`~|\\'\"<>?/",
  "-_=+[]{}:;",
};

constexpr uint16_t C_BG      = TFT_BLACK;
constexpr uint16_t C_TITLE   = 0x10A2;
constexpr uint16_t C_TITLE_T = TFT_YELLOW;
constexpr uint16_t C_BUF_BG  = 0x18C3;
constexpr uint16_t C_BUF_FG  = TFT_WHITE;
constexpr uint16_t C_KEY_BG  = 0x2104;
constexpr uint16_t C_KEY_FG  = TFT_WHITE;
constexpr uint16_t C_KEY_BDR = 0x05A0;   // emerald (AmeriMine brand) instead of cyan
constexpr uint16_t C_CTRL_BG = 0x31A6;
constexpr uint16_t C_HI_BG   = 0x05A0;   // emerald highlight
constexpr uint16_t C_X_FG    = TFT_RED;
constexpr uint16_t C_MODE_BG = 0x0861;
constexpr uint16_t C_DIM_FG  = 0x8C71;
}  // namespace

constexpr Keyboard::CtrlHit Keyboard::kModeLowerBtn;
constexpr Keyboard::CtrlHit Keyboard::kModeUpperBtn;
constexpr Keyboard::CtrlHit Keyboard::kModeNumBtn;
constexpr Keyboard::CtrlHit Keyboard::kModeSymBtn;
constexpr Keyboard::CtrlHit Keyboard::kPasswordShowBtn;
constexpr Keyboard::CtrlHit Keyboard::kCtrlShiftBtn;
constexpr Keyboard::CtrlHit Keyboard::kCtrlModeBtn;
constexpr Keyboard::CtrlHit Keyboard::kCtrlBkspBtn;
constexpr Keyboard::CtrlHit Keyboard::kCtrlSpaceBtn;
constexpr Keyboard::CtrlHit Keyboard::kCtrlOkBtn;

bool Keyboard::begin(TFT_eSPI& tft) {
  tft_ = &tft;
  return true;
}

void Keyboard::open(const char* title, const char* initial, size_t maxLen) {
  open(title, initial, maxLen, /*passwordMode=*/false);
}

void Keyboard::open(const char* title, const char* initial, size_t maxLen,
                    bool passwordMode) {
  maxLen_ = maxLen < kMaxBuffer ? maxLen : kMaxBuffer;
  if (title) {
    strncpy(title_, title, sizeof(title_) - 1);
    title_[sizeof(title_) - 1] = 0;
  } else {
    title_[0] = 0;
  }
  if (initial) {
    strncpy(buffer_, initial, maxLen_);
    buffer_[maxLen_] = 0;
  } else {
    buffer_[0] = 0;
  }
  layer_ = Layer::Lower;
  passwordMode_ = passwordMode;
  passwordVisible_ = !passwordMode;
  open_ = true;
  result_ = Result::Active;
  needsRenderKeys_ = true;
  needsRenderBuffer_ = true;
}

void Keyboard::close() {
  open_ = false;
  result_ = Result::Cancelled;
}

const char* Keyboard::rowForLayer(int row) const {
  switch (layer_) {
    case Layer::Lower:   return kLowerRows[row];
    case Layer::Upper:   return kUpperRows[row];
    case Layer::Numbers: return kNumberRows[row];
    case Layer::Symbols: return kSymbolRows[row];
  }
  return kLowerRows[row];
}

const char* Keyboard::modeLabel() const {
  switch (layer_) {
    case Layer::Lower:   return "abc";
    case Layer::Upper:   return "ABC";
    case Layer::Numbers: return "123";
    case Layer::Symbols: return "#+=";
  }
  return "abc";
}

void Keyboard::drawTitle() {
  tft_->fillRect(0, 0, kScreenW, kTitleBarH, C_TITLE);
  tft_->drawFastHLine(0, kTitleBarH, kScreenW, C_KEY_BDR);
  tft_->setTextDatum(ML_DATUM);
  tft_->setTextColor(C_TITLE_T, C_TITLE);
  tft_->drawString(title_[0] ? title_ : "Edit", 8, kTitleBarH / 2, 2);
  tft_->setTextDatum(MR_DATUM);
  tft_->setTextColor(C_X_FG, C_TITLE);
  tft_->drawString("CANCEL", kScreenW - 6, kTitleBarH / 2, 1);
}

void Keyboard::drawModeStrip() {
  const CtrlHit modes[4] = {
    kModeLowerBtn, kModeUpperBtn, kModeNumBtn, kModeSymBtn,
  };
  const Layer layers[4] = {
    Layer::Lower, Layer::Upper, Layer::Numbers, Layer::Symbols,
  };
  for (int i = 0; i < 4; ++i) {
    const bool active = (layer_ == layers[i]);
    const uint16_t bg = active ? C_HI_BG : C_MODE_BG;
    const uint16_t fg = active ? TFT_WHITE : C_DIM_FG;
    const CtrlHit& b = modes[i];
    tft_->fillRect(b.x + 1, b.y, b.w - 2, b.h, bg);
    tft_->drawRect(b.x + 1, b.y, b.w - 2, b.h, active ? TFT_WHITE : C_KEY_BDR);
    tft_->setTextDatum(MC_DATUM);
    tft_->setTextColor(fg, bg);
    tft_->drawString(b.label, b.x + b.w / 2, b.y + b.h / 2, 1);
  }
}

void Keyboard::drawBuffer() {
  tft_->fillRect(0, kBufferY, kScreenW, kBufferH, C_BUF_BG);
  tft_->setTextDatum(ML_DATUM);
  tft_->setTextColor(C_BUF_FG, C_BUF_BG);
  const int textRight = passwordMode_ ? (kPasswordShowBtn.x - 6) : (kScreenW - 6);
  const int maxChars = passwordMode_ ? 18 : 27;
  char disp[32];
  const size_t len = strlen(buffer_);
  const size_t room = min(static_cast<size_t>(maxChars), sizeof(disp) - 2);
  if (passwordMode_ && !passwordVisible_) {
    const size_t visibleLen = len > room ? room : len;
    for (size_t i = 0; i < visibleLen; ++i) disp[i] = '*';
    disp[visibleLen] = '_';
    disp[visibleLen + 1] = 0;
  } else if (len > room) {
    snprintf(disp, sizeof(disp), "%s_", buffer_ + (len - room));
  } else {
    snprintf(disp, sizeof(disp), "%s_", buffer_);
  }
  tft_->fillRect(0, kBufferY, textRight, kBufferH, C_BUF_BG);
  tft_->drawRect(2, kBufferY + 2, textRight - 4, kBufferH - 4, C_KEY_BDR);
  tft_->drawString(disp, 8, kBufferY + kBufferH / 2, 2);
  if (passwordMode_) {
    drawShowHideButton();
  }
  needsRenderBuffer_ = false;
}

void Keyboard::drawShowHideButton() {
  const char* label = passwordVisible_ ? "HIDE" : "SHOW";
  const uint16_t bg = passwordVisible_ ? C_HI_BG : C_CTRL_BG;
  tft_->fillRoundRect(kPasswordShowBtn.x, kPasswordShowBtn.y,
                      kPasswordShowBtn.w, kPasswordShowBtn.h, 3, bg);
  tft_->drawRoundRect(kPasswordShowBtn.x, kPasswordShowBtn.y,
                      kPasswordShowBtn.w, kPasswordShowBtn.h, 3, TFT_WHITE);
  tft_->setTextDatum(MC_DATUM);
  tft_->setTextColor(TFT_WHITE, bg);
  tft_->drawString(label, kPasswordShowBtn.x + kPasswordShowBtn.w / 2,
                   kPasswordShowBtn.y + kPasswordShowBtn.h / 2, 1);
}

void Keyboard::drawKeyCell(int col, int row, char label, bool highlight) {
  const int x = col * kKeyColW;
  const int y = kKeyRowTop + row * kKeyRowH;
  tft_->fillRoundRect(x + 1, y + 1, kKeyColW - 2, kKeyRowH - 2, 4,
                      highlight ? C_HI_BG : C_KEY_BG);
  tft_->drawRoundRect(x + 1, y + 1, kKeyColW - 2, kKeyRowH - 2, 4, C_KEY_BDR);
  tft_->setTextDatum(MC_DATUM);
  tft_->setTextColor(C_KEY_FG, highlight ? C_HI_BG : C_KEY_BG);
  char s[2] = {label, 0};
  tft_->drawString(s, x + kKeyColW / 2, y + kKeyRowH / 2, 2);
}

void Keyboard::drawCtrlCell(int x, int w, const char* label, bool highlight) {
  const int y = (w == kCtrlSpaceBtn.w || w == kCtrlOkBtn.w) ? kBottomRowTop : kCtrlRowTop;
  const int h = (y == kBottomRowTop) ? kBottomRowH : kCtrlRowH;
  tft_->fillRoundRect(x + 1, y + 1, w - 2, h - 2, 4,
                      highlight ? C_HI_BG : C_CTRL_BG);
  tft_->drawRoundRect(x + 1, y + 1, w - 2, h - 2, 4, C_KEY_BDR);
  tft_->setTextDatum(MC_DATUM);
  tft_->setTextColor(C_KEY_FG, highlight ? C_HI_BG : C_CTRL_BG);
  tft_->drawString(label, x + w / 2, y + h / 2, 2);
}

void Keyboard::drawAllKeys() {
  drawModeStrip();
  for (int row = 0; row < 3; ++row) {
    const char* src = rowForLayer(row);
    for (int col = 0; col < 10; ++col) {
      drawKeyCell(col, row, src[col], false);
    }
  }
  drawCtrlCell(kCtrlShiftBtn.x, kCtrlShiftBtn.w, kCtrlShiftBtn.label,
               layer_ == Layer::Upper);
  drawCtrlCell(kCtrlModeBtn.x,  kCtrlModeBtn.w,  modeLabel(), false);
  drawCtrlCell(kCtrlBkspBtn.x,  kCtrlBkspBtn.w,  kCtrlBkspBtn.label, false);
  drawCtrlCell(kCtrlSpaceBtn.x, kCtrlSpaceBtn.w, kCtrlSpaceBtn.label, false);
  drawCtrlCell(kCtrlOkBtn.x,    kCtrlOkBtn.w,    kCtrlOkBtn.label,   false);
  needsRenderKeys_ = false;
}

bool Keyboard::hitCtrl(const CtrlHit& b, int x, int y) const {
  return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

void Keyboard::render() {
  if (!tft_ || !open_) return;
  if (needsRenderKeys_) {
    tft_->fillScreen(C_BG);
    drawTitle();
    drawAllKeys();
    needsRenderBuffer_ = true;
  }
  if (needsRenderBuffer_) {
    drawBuffer();
  }
}

Keyboard::Result Keyboard::feedTap(int x, int y) {
  if (!open_) return result_;

  if (y < kTitleBarH && x > kScreenW - 78) {
    open_ = false;
    result_ = Result::Cancelled;
    return result_;
  }

  if (hitCtrl(kCtrlShiftBtn, x, y)) {
    if (layer_ == Layer::Lower) layer_ = Layer::Upper;
    else if (layer_ == Layer::Upper) layer_ = Layer::Lower;
    else layer_ = Layer::Upper;
    needsRenderKeys_ = true;
    return Result::Active;
  }
  if (hitCtrl(kModeLowerBtn, x, y)) { layer_ = Layer::Lower; needsRenderKeys_ = true; return Result::Active; }
  if (hitCtrl(kModeUpperBtn, x, y)) { layer_ = Layer::Upper; needsRenderKeys_ = true; return Result::Active; }
  if (hitCtrl(kModeNumBtn,   x, y)) { layer_ = Layer::Numbers; needsRenderKeys_ = true; return Result::Active; }
  if (hitCtrl(kModeSymBtn,   x, y)) { layer_ = Layer::Symbols; needsRenderKeys_ = true; return Result::Active; }
  if (hitCtrl(kCtrlModeBtn, x, y)) {
    switch (layer_) {
      case Layer::Lower:   layer_ = Layer::Upper;   break;
      case Layer::Upper:   layer_ = Layer::Numbers; break;
      case Layer::Numbers: layer_ = Layer::Symbols; break;
      case Layer::Symbols: layer_ = Layer::Lower;   break;
    }
    needsRenderKeys_ = true;
    return Result::Active;
  }
  if (hitCtrl(kCtrlBkspBtn, x, y)) {
    const size_t len = strlen(buffer_);
    if (len > 0) { buffer_[len - 1] = 0; needsRenderBuffer_ = true; }
    return Result::Active;
  }
  if (hitCtrl(kPasswordShowBtn, x, y)) {
    if (passwordMode_) {
      passwordVisible_ = !passwordVisible_;
      needsRenderKeys_ = true;
      needsRenderBuffer_ = true;
    }
    return Result::Active;
  }
  if (hitCtrl(kCtrlSpaceBtn, x, y)) {
    const size_t len = strlen(buffer_);
    if (len < maxLen_) { buffer_[len] = ' '; buffer_[len + 1] = 0; needsRenderBuffer_ = true; }
    return Result::Active;
  }
  if (hitCtrl(kCtrlOkBtn, x, y)) {
    open_ = false;
    result_ = Result::Confirmed;
    return result_;
  }

  for (int row = 0; row < 3; ++row) {
    const int ry = kKeyRowTop + row * kKeyRowH;
    if (y >= ry && y < ry + kKeyRowH) {
      const int col = x / kKeyColW;
      if (col < 0 || col > 9) return Result::Active;
      const char* src = rowForLayer(row);
      const char ch = src[col];
      const size_t len = strlen(buffer_);
      if (len < maxLen_) { buffer_[len] = ch; buffer_[len + 1] = 0; needsRenderBuffer_ = true; }
      return Result::Active;
    }
  }

  return Result::Active;
}
