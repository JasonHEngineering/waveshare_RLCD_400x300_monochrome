// ============================================================================
//  KEY button (GPIO 18): press / double / triple press, hold, long hold
//
//  An interrupt records every edge with its own time stamp, so presses aren't
//  lost while the loop is busy (microphone reads, a screen refresh, a web
//  request). btnPoll() then turns the edges into events, using those times.
// ============================================================================
#pragma once

enum { BTN_NONE = 0, BTN_CLICK1, BTN_CLICK2, BTN_CLICK3, BTN_HOLD, BTN_LONG };

static const uint32_t BTN_DEBOUNCE_MS = 25;     // edges closer than this are contact bounce
static const uint32_t BTN_HOLD_MS     = 650;    // held this long = "hold" (talk)
static const uint32_t BTN_LONG_MS     = 2000;   // held this long = "long hold" (setup)
static const uint32_t BTN_MULTI_MS    = 450;    // max gap between the presses of a double / triple press

static volatile uint32_t btnQT[16];
static volatile uint8_t  btnQL[16];
static volatile uint8_t  btnQHead = 0, btnQTail = 0;
static volatile bool     btnIsrLevel = false;   // last accepted level (true = pressed)
static volatile uint32_t btnIsrLast = 0;

static void IRAM_ATTR btnIsr()
{
  bool p = gpio_get_level((gpio_num_t)BUTTON_PIN) == 0;
  uint32_t t = millis();
  if (p == btnIsrLevel || t - btnIsrLast < BTN_DEBOUNCE_MS) return;
  btnIsrLevel = p; btnIsrLast = t;
  uint8_t n = (btnQHead + 1) & 15;
  if (n == btnQTail) return;                    // queue full: drop
  btnQT[btnQHead] = t; btnQL[btnQHead] = p; btnQHead = n;
}

void btnBegin()
{
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  btnIsrLevel = digitalRead(BUTTON_PIN) == LOW;
  attachInterrupt(digitalPinToInterrupt(BUTTON_PIN), btnIsr, CHANGE);
}

static bool btnDown = false, btnHoldSent = false, btnLongSent = false, btnIgnore = false;
static uint32_t btnDownAt = 0, btnUpAt = 0;
static int btnClicks = 0;

// Something else used this press (e.g. it ended a recording): drop what's
// queued and ignore the rest of the press.
void btnFlush()
{
  noInterrupts(); btnQTail = btnQHead; interrupts();
  btnClicks = 0;
  btnDown = btnIsrLevel;
  btnIgnore = btnDown;
}

// True while a press is in progress or a double / triple press may follow
bool btnBusy() { return btnDown || btnClicks > 0 || btnQHead != btnQTail; }

static const char *btnName(int e)
{
  static const char *n[] = {"none", "press", "double press", "triple press", "hold", "long hold"};
  return n[e];
}

static int btnEvent(int e) { if (e) Serial.printf("[btn] %s\n", btnName(e)); return e; }

int btnPoll(bool multi)
{
  uint32_t now = millis();
  // the interrupt can miss the last edge of a burst of bounce: re-sync to the pin
  bool lvl = digitalRead(BUTTON_PIN) == LOW;
  noInterrupts();
  if (lvl != btnIsrLevel && now - btnIsrLast > 60) {
    btnIsrLevel = lvl; btnIsrLast = now;
    uint8_t n = (btnQHead + 1) & 15;
    if (n != btnQTail) { btnQT[btnQHead] = now; btnQL[btnQHead] = lvl; btnQHead = n; }
  }
  interrupts();

  while (btnQTail != btnQHead) {                // edges, oldest first
    uint32_t t = btnQT[btnQTail];
    bool p = btnQL[btnQTail];
    btnQTail = (btnQTail + 1) & 15;
    if (p) {
      btnDown = true; btnDownAt = t; btnHoldSent = btnLongSent = false;
    } else {
      btnDown = false;
      if (btnIgnore) { btnIgnore = false; continue; }
      if (btnHoldSent) { btnClicks = 0; continue; }
      btnClicks++; btnUpAt = t;
      if (!multi) { btnClicks = 0; return btnEvent(BTN_CLICK1); }
      if (btnClicks >= 3) { btnClicks = 0; return btnEvent(BTN_CLICK3); }   // no need to wait
    }
  }

  if (btnDown && !btnIgnore) {
    if (!btnHoldSent && now - btnDownAt >= BTN_HOLD_MS) { btnHoldSent = true; btnClicks = 0; return btnEvent(BTN_HOLD); }
    if (btnHoldSent && !btnLongSent && now - btnDownAt >= BTN_LONG_MS) { btnLongSent = true; return btnEvent(BTN_LONG); }
  } else if (!btnDown && btnClicks && now - btnUpAt > BTN_MULTI_MS) {
    int c = min(btnClicks, 3);
    btnClicks = 0;
    return btnEvent(c);                           // BTN_CLICK1 / 2
  }
  return BTN_NONE;
}
