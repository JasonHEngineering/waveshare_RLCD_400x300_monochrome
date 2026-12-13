// ============================================================================
//  Ask AI screen  (included from the .ino) - Claude and ChatGPT, with a
//  running conversation (follow-up questions keep the context).
//
//  Ported from the LilyGo T4-S3 SmartClock "Ask AI" page and adapted to the
//  400x300 monochrome RLCD and the single KEY button (GPIO 18):
//
//    hold KEY ......... talk while held, release to stop (hold-to-talk)
//    speak ............ (if ask_voice_trigger=1) recording starts by itself and
//                       stops after a short pause, like V2
//    press KEY ........ next screen     (while an answer is coming: stop it)
//    double press ..... switch Claude <-> ChatGPT (each tab keeps its own chat)
//    triple press ..... new chat (forget this tab's conversation)
//
//  Flow: recording -> OpenAI speech-to-text -> "You said: ..." for 2.5 s
//  (press to cancel) -> the reply streams onto the screen. Ask again and it's
//  sent as a follow-up: the earlier questions and answers (up to 10 pairs)
//  go with it, so "and what about tomorrow?" works.
//
//  Claude: Anthropic Messages API (POST /v1/messages, streamed, anthropic-
//  version 2026-10-21), models Claude Opus 5.5 / Sonnet 5.5 / Haiku 5.5 with
//  an effort setting, and server-side fallbacks on Opus / Sonnet.
//  ChatGPT: OpenAI Chat Completions API (streamed), any model ID; reasoning
//  effort is sent only to reasoning models (gpt-5 / gpt-6 / o-series).
//  Both connections verify the server certificate (ESP32 root CA bundle).
// ============================================================================
#pragma once
#include <NetworkClientSecure.h>

// Speech-to-text: gpt-transcribe (OpenAI's named replacement for gpt-4o-mini-transcribe,
// which shuts down on 26 Feb 2027). If the account can't use it, the older model is tried.
static const char *const ASK_STT_MODELS[] = {"gpt-transcribe", "gpt-4o-mini-transcribe"};
static int askSttModel = 0;                                   // the one that worked last

extern const uint8_t ask_ca_start[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t ask_ca_end[]   asm("_binary_x509_crt_bundle_end");

static const char *const ASK_MODEL_ID[]   = {"claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5"};
static const char *const ASK_MODEL_NAME[] = {"Opus 5.5", "Sonnet 5.5", "Haiku 5.5"};
static const float ASK_PRICE_IN[]  = {4.0f, 2.0f, 0.10f};   // US$ per million tokens
static const float ASK_PRICE_OUT[] = {20.0f, 10.0f, 0.50f};
static const char *const ASK_EFFORT[] = {"low", "medium", "high"};
static const float ASK_STT_PER_MIN = 0.003f;                 // estimate, US$ / minute of audio
static const char *const ASK_PROV_NAME[] = {"Claude", "ChatGPT"};

static const int ASK_RATE = 16000;                           // codec runs at SAMPLE_RATE (16 kHz mono)
static const int ASK_MAX_SEC = 30;                           // hold-to-talk limit
static const int ASK_VAD_MAX_SEC = 15;                       // voice-triggered limit
static const int ASK_MAX_TURNS = 10;                         // remembered question/answer pairs per tab
static const unsigned long ASK_REVIEW_MS = 2500;             // "You said" before sending
static const unsigned long ASK_PAGE_MS = 7000;               // long answers: next page every 7 s

// OpenAI: does the model take reasoning_effort? (reasoning models only; others reject it)
static bool gptReasoning(const char *m)
{
  return !strncmp(m, "gpt-5", 5) || !strncmp(m, "gpt-6", 5) || !strncmp(m, "o1", 2) || !strncmp(m, "o3", 2) || !strncmp(m, "o4", 2);
}
// OpenAI list prices, US$ per million tokens; unknown -> 2 / 10
static void gptPrice(const char *m, float &in, float &out)
{
  struct P { const char *id; float i, o; };
  static const P T[] = {{"gpt-6-luna", 0.10f, 0.50f}, {"gpt-6.1-terra", 1.0f, 5.0f}, {"gpt-6.2-sol", 2.0f, 10.0f},
                        {"gpt-6.2-astra", 8.0f, 40.0f}};
  in = 2.0f; out = 10.0f;
  for (const P &p : T) if (!strcmp(m, p.id)) { in = p.i; out = p.o; }
}

static const char ASK_SYSTEM[] =
  "answering questions spoken aloud to a small desk clock in Singapore. "
  "Your reply appears on a 400x300 pixel black-and-white screen in a plain font. Write plain text only: no markdown, "
  "no asterisks or hashes, no tables, no emoji, no LaTeX. Use short paragraphs; for steps or lists, "
  "start lines with '1.' or '-'. Keep answers under about 80 words unless the user asks for more detail. "
  "The question came from speech-to-text, so it may contain misheard words: answer the most likely "
  "intended question, and if it is genuinely unclear, ask a short clarifying question. Use metric units "
  "and Singapore conventions (SGD, 24-hour time) unless asked otherwise. Reply in the language of the question. "
  "Each user message starts with a bracketed line giving the clock's current local time and weather; "
  "use it when relevant and do not mention it otherwise.";

enum AskState { AS_IDLE = 0, AS_REVIEW, AS_WAITING, AS_STREAMING };
AskState askState = AS_IDLE;

struct AskTurn { String q, apiQ, a; bool done, failed; };
int askProv = 0;                                  // tab: 0 Claude, 1 ChatGPT
AskTurn askTurnsP[2][ASK_MAX_TURNS + 1];
int askNTurnsP[2] = {0, 0};
#define askTurns askTurnsP[askProv]
#define askNTurns askNTurnsP[askProv]
String askPending;                                // transcript waiting to be sent
unsigned long askReviewAt = 0;
String askErr;                                    // last error (shown under the conversation)
String askStop;                                   // why the last answer ended early
bool askNeedRedraw = true;
unsigned long askLastDraw = 0;

// audio
int16_t *askPcm = nullptr;
int askSamples = 0;
static int16_t *askRing = nullptr;                // voice trigger: frames before the trigger
static const int ASK_FRAME = 1024;                // samples per codec read (64 ms)
static const int ASK_RING_FRAMES = 5;
static int askRingPos = 0, askRingFill = 0, askVadCount = 0;

// streaming
struct AskHttp;
AskHttp *askHttp = nullptr;
String askLine;
unsigned long askLastByte = 0;
long askInTok = 0, askOutTok = 0;

// usage counters (NVS "ask")
Preferences askPrefs;
static bool askPrefsOpen = false;
static uint32_t askDay = 0, askMon = 0;
static int askDayCount = 0;
static float askMonCost = 0;

static bool askEnsurePrefs() { if (!askPrefsOpen) askPrefsOpen = askPrefs.begin("ask", false); return askPrefsOpen; }
static void askLoadUsage()
{
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  uint32_t day = (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday, mon = day / 100;
  if (!askEnsurePrefs()) return;
  askDay = askPrefs.getUInt("day", 0); askDayCount = askPrefs.getInt("dcnt", 0);
  askMon = askPrefs.getUInt("mon", 0); askMonCost = askPrefs.getFloat("cost", 0);
  if (now > 1700000000) {                         // only roll over with a real clock
    if (askDay != day) { askDay = day; askDayCount = 0; }
    if (askMon != mon) { askMon = mon; askMonCost = 0; }
  }
}
static void askSaveUsage()
{
  if (!askEnsurePrefs()) return;
  askPrefs.putUInt("day", askDay); askPrefs.putInt("dcnt", askDayCount);
  askPrefs.putUInt("mon", askMon); askPrefs.putFloat("cost", askMonCost);
}

// ============================================================================
//  Small HTTPS client: verified TLS, request written by hand, response read
//  byte by byte (handles chunked transfer and Content-Length)
// ============================================================================
struct AskHttp {
  NetworkClientSecure cli;
  int status = 0;
  bool chunked = false, eof = false;
  long left = -1;                                 // Content-Length left, or bytes left in this chunk
  bool open(const char *host)
  {
    for (int a = 0; a < 2; a++) {                 // a first handshake can fail on a WiFi hiccup
      cli.setCACertBundle(ask_ca_start, ask_ca_end - ask_ca_start);
      cli.setTimeout(20);
      if (cli.connect(host, 443)) return true;
      char e[96] = "";
      int code = cli.lastError(e, sizeof(e));
      Serial.printf("[ask] TLS connect to %s failed (try %d): %d %s, RSSI %d, largest internal block %u\n", host, a + 1, code, e,
                    (int)WiFi.RSSI(), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
      cli.stop();
      if (a == 0) delay(500);
    }
    return false;
  }
  bool writeAll(const uint8_t *p, size_t n)
  {
    while (n) {
      size_t w = cli.write(p, min(n, (size_t)4096));
      if (!w) return false;
      p += w; n -= w;
    }
    return true;
  }
  bool writeStr(const String &s) { return writeAll((const uint8_t *)s.c_str(), s.length()); }
  int rawRead(uint32_t waitMs)
  {
    unsigned long t0 = millis();
    while (!cli.available()) {
      if (!cli.connected() || millis() - t0 > waitMs) return -1;
      delay(2);
    }
    return cli.read();
  }
  String rawLine(uint32_t waitMs)
  {
    String s;
    for (;;) {
      int c = rawRead(waitMs);
      if (c < 0 || c == '\n') break;
      if (c != '\r') s += (char)c;
    }
    return s;
  }
  bool readHeaders(uint32_t waitMs)
  {
    String st = rawLine(waitMs);
    if (!st.startsWith("HTTP/")) return false;
    status = st.substring(st.indexOf(' ') + 1).toInt();
    for (;;) {
      String h = rawLine(waitMs);
      if (!h.length()) break;
      String l = h; l.toLowerCase();
      if (l.startsWith("transfer-encoding:") && l.indexOf("chunked") > 0) chunked = true;
      if (l.startsWith("content-length:")) left = l.substring(15).toInt();
    }
    if (chunked) left = 0;
    return true;
  }
  // next body byte: -1 = none yet (try later), -2 = end of body
  int readByte(uint32_t waitMs = 0)
  {
    if (eof) return -2;
    if (chunked && left == 0) {
      if (!cli.available() && cli.connected() && !waitMs) return -1;
      String sz = rawLine(5000);
      if (!sz.length()) sz = rawLine(5000);       // the CRLF after the previous chunk
      left = strtol(sz.c_str(), nullptr, 16);
      if (left <= 0) { eof = true; return -2; }
    }
    if (!chunked && left == 0) { eof = true; return -2; }
    if (!cli.available()) {
      if (!cli.connected()) { eof = true; return -2; }
      if (!waitMs) return -1;
      int c = rawRead(waitMs);
      if (c < 0) { if (!cli.connected()) eof = true; return eof ? -2 : -1; }
      if (left > 0) left--;
      return c;
    }
    int c = cli.read();
    if (left > 0) left--;
    return c;
  }
  String readBody(size_t maxLen = 16384)
  {
    String b;
    for (;;) {
      int c = readByte(15000);
      if (c < 0) break;
      if (b.length() < maxLen) b += (char)c;
    }
    return b;
  }
  void close() { cli.stop(); }
};

static String askApiError(const String &body, int status)
{
  JsonDocument d;
  String m;
  if (!deserializeJson(d, body)) m = d["error"]["message"] | "";
  if (!m.length()) m = String("HTTP ") + status;
  if (m.length() > 160) m = m.substring(0, 157) + "...";
  return m;
}

// ============================================================================
//  Text: strip markdown, map typographic symbols, drop what the font lacks.
//  The answer font (WenQuanYi 16, GB2312) has Latin and Chinese, so CJK is kept.
// ============================================================================
static String askClean(const String &in)
{
  String o; o.reserve(in.length());
  const char *s = in.c_str(); int n = in.length();
  bool lineStart = true;
  for (int i = 0; i < n;) {
    uint8_t c = s[i]; uint32_t cp; int len = 1;
    if (c < 0x80) cp = c;
    else if ((c & 0xE0) == 0xC0 && i + 1 < n) { cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); len = 2; }
    else if ((c & 0xF0) == 0xE0 && i + 2 < n) { cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); len = 3; }
    else if ((c & 0xF8) == 0xF0) { cp = 0; len = 4; }                    // emoji etc.
    else { cp = '?'; }
    if (i + len > n) break;
    const char *raw = s + i;
    i += len;
    if (cp == '*' || cp == '`') continue;                                 // markdown emphasis / code
    if (cp == '#' && lineStart) { while (i < n && (s[i] == '#' || s[i] == ' ')) i++; continue; }
    const char *rep = nullptr;
    switch (cp) {
      case 0x2018: case 0x2019: case 0x201B: case 0x2032: rep = "'"; break;
      case 0x201C: case 0x201D: case 0x2033: rep = "\""; break;
      case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: rep = "-"; break;
      case 0x2026: rep = "..."; break;
      case 0x2022: case 0x25CF: case 0x25E6: case 0x2023: rep = "-"; break;
      case 0x2192: rep = "->"; break;
      case 0x2264: rep = "<="; break;
      case 0x2265: rep = ">="; break;
      case 0x2248: rep = "~"; break;
      case 0x00B0: rep = " deg"; break;
      case 0x00A0: case 0x2009: case 0x202F: case 0x2002: case 0x2003: case 0x3000: rep = " "; break;
      case '\t': rep = " "; break;
    }
    if (rep) { o += rep; lineStart = false; continue; }
    if (cp == 0 || cp == '\r') continue;
    if (cp >= 0x80 && cp < 0xA0) continue;
    if (cp >= 0x2000 && cp < 0x2E80 && cp != 0x2116) continue;          // symbols the font doesn't have
    o.concat(raw, len);
    lineStart = (cp == '\n');
  }
  return o;
}

// ============================================================================
//  Layout of the conversation (wrapped lines that point into the turn texts)
// ============================================================================
#define ASK_FONT u8g2_font_wqy16_t_gb2312
static const int ASK_HDR_H = 26;
static const int ASK_TOP = 30, ASK_BOT = 274;                 // conversation area
static const int ASK_TXT_X = 6, ASK_TXT_W = W - 18;

enum { AL_YOU = 0, AL_AI, AL_Q, AL_A, AL_NOTE, AL_ERR, AL_GAP };
struct AskLine { int8_t turn; uint8_t kind; uint16_t start, len; };
static const int ASK_MAXLINES = 360;
static AskLine askLines[ASK_MAXLINES];
static int askNLines = 0, askTotalH = 0, askLastTurnY = 0;
static String askCleanA[ASK_MAX_TURNS + 1];
static int askCleanSrcLen[ASK_MAX_TURNS + 1];
static int askScroll = 0;                                      // px from the top of the conversation
static unsigned long askPageAt = 0;
static bool askFollow = true;

static int askLineH(uint8_t k) { return k == AL_YOU || k == AL_AI ? 21 : k == AL_GAP ? 9 : 19; }

static void askAddLine(int turn, uint8_t kind, int start = 0, int len = 0)
{
  if (askNLines >= ASK_MAXLINES) return;
  askLines[askNLines++] = {(int8_t)turn, kind, (uint16_t)start, (uint16_t)len};
  askTotalH += askLineH(kind);
}

static const String &askLineSrc(const AskLine &l)
{
  static const String none;
  if (l.kind == AL_Q) return askTurns[l.turn].q;
  if (l.kind == AL_A) return askCleanA[l.turn];
  if (l.kind == AL_ERR) return askErr;
  if (l.kind == AL_NOTE) return l.turn < 0 ? askStop : none;
  return none;
}

static int askUtf8Len(uint8_t c) { return c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1; }

static int askWidth(const char *p, int a, int b)
{
  char buf[256];
  int n = min(b - a, (int)sizeof(buf) - 1);
  memcpy(buf, p + a, n); buf[n] = 0;
  return u8g2.getUTF8Width(buf);
}

// Word wrap for English, character wrap for Chinese
static void askWrap(const String &s, uint8_t kind, int turn)
{
  u8g2.setFont(ASK_FONT);
  const char *p = s.c_str();
  int n = s.length(), i = 0;
  while (i < n) {
    int e = i; while (e < n && p[e] != '\n') e++;
    int ls = i; while (ls < e && p[ls] == ' ') ls++;
    if (ls >= e) { if (e < n && askNLines && askLines[askNLines - 1].kind != AL_GAP) askAddLine(turn, AL_GAP); i = e + 1; continue; }
    int lineStart = ls, lineEnd = ls, q = ls;
    while (q < e) {
      int t;
      uint8_t c = p[q];
      if (c == ' ') t = q + 1;
      else if (c < 0x80) { t = q; while (t < e && (uint8_t)p[t] < 0x80 && p[t] != ' ') t++; }
      else t = min(e, q + askUtf8Len(c));
      if (t - lineStart < 250 && askWidth(p, lineStart, t) <= ASK_TXT_W) { lineEnd = t; q = t; continue; }
      if (lineEnd > lineStart) {                                 // break before this token
        int le = lineEnd; while (le > lineStart && p[le - 1] == ' ') le--;
        askAddLine(turn, kind, lineStart, le - lineStart);
        lineStart = q; while (lineStart < e && p[lineStart] == ' ') lineStart++;
        q = lineEnd = lineStart;
        continue;
      }
      int k = q;                                                 // one token wider than the line
      while (k < t) { int k2 = min(t, k + askUtf8Len(p[k])); if (k > lineStart && askWidth(p, lineStart, k2) > ASK_TXT_W) break; k = k2; }
      askAddLine(turn, kind, lineStart, k - lineStart);
      lineStart = q = lineEnd = k;
    }
    if (lineEnd > lineStart) askAddLine(turn, kind, lineStart, lineEnd - lineStart);
    i = e + 1;
  }
}

static void askLayout()
{
  askNLines = 0; askTotalH = 0; askLastTurnY = 0;
  for (int i = 0; i < askNTurns; i++) {
    AskTurn &t = askTurns[i];
    if (i == askNTurns - 1) askLastTurnY = askTotalH;
    askAddLine(i, AL_YOU);
    askWrap(t.q, AL_Q, i);
    askAddLine(i, AL_AI);
    if ((int)t.a.length() != askCleanSrcLen[i]) { askCleanA[i] = askClean(t.a); askCleanSrcLen[i] = t.a.length(); }
    if (askCleanA[i].length()) askWrap(askCleanA[i], AL_A, i);
    else if (!t.done) askAddLine(i, AL_NOTE);                    // "Thinking ..."
    if (t.failed) askAddLine(i, AL_NOTE);                        // "(no answer)"
    if (askStop.length() && i == askNTurns - 1) askAddLine(-1, AL_NOTE);
    askAddLine(i, AL_GAP);
  }
  if (askErr.length()) askWrap(askErr, AL_ERR, 0);
}

static int askMaxScroll() { return max(0, askTotalH - (ASK_BOT - ASK_TOP)); }

static void askForgetClean()
{
  for (int i = 0; i <= ASK_MAX_TURNS; i++) { askCleanA[i] = ""; askCleanSrcLen[i] = -1; }
}

// ============================================================================
//  Drawing
// ============================================================================
static bool askKeysOk() { return cfg.openaiKey[0] && (askProv == 1 || cfg.claudeKey[0]); }

static int askTextW(const char *s)
{
  int16_t x1, y1; uint16_t w, h;
  canvas.getTextBounds(s, 0, 0, &x1, &y1, &w, &h);
  return w;
}

static void askCentered(const char *s, int y)
{
  canvas.setCursor((W - askTextW(s)) / 2, y);
  canvas.print(s);
}

static void askU8Centered(const char *s, int y)
{
  u8g2.setFont(ASK_FONT);
  u8g2.drawUTF8((W - u8g2.getUTF8Width(s)) / 2, y, s);
}

static void askDrawHeader()
{
  canvas.setTextWrap(false);
  canvas.setFont(&FreeSansBold9pt7b);
  const char *tab = ASK_PROV_NAME[askProv];
  int tw = askTextW(tab) + 16;
  canvas.fillRoundRect(2, 2, tw, 21, 5, 1);
  canvas.setTextColor(0);
  canvas.setCursor(10, 18); canvas.print(tab);
  canvas.setTextColor(1);
  char b[64];
  canvas.setFont(&FreeSans9pt7b);
  if (askProv == 0) snprintf(b, sizeof(b), "%s, %s", ASK_MODEL_NAME[cfg.askModel], ASK_EFFORT[cfg.askEffort]);
  else if (gptReasoning(cfg.gptModel)) snprintf(b, sizeof(b), "%s, %s", cfg.gptModel, ASK_EFFORT[cfg.gptEffort]);
  else snprintf(b, sizeof(b), "%s", cfg.gptModel);
  canvas.setCursor(tw + 10, 18); canvas.print(b);
  snprintf(b, sizeof(b), "%d/%d  $%.2f", askDayCount, cfg.askDaily, askMonCost);
  canvas.setCursor(W - 6 - askTextW(b), 18); canvas.print(b);
  canvas.drawFastHLine(0, ASK_HDR_H - 1, W, 1);
}

static void askDrawFooter(const char *s)
{
  canvas.fillRect(0, ASK_BOT + 1, W, H - ASK_BOT - 1, 0);
  canvas.drawFastHLine(0, ASK_BOT + 2, W, 1);
  canvas.setFont(&FreeSans9pt7b);
  canvas.setTextColor(1);
  askCentered(s, H - 6);
}

static void askDrawConversation()
{
  int y = ASK_TOP - askScroll;
  u8g2.setFontMode(1);
  u8g2.setForegroundColor(1);
  for (int i = 0; i < askNLines; i++) {
    const AskLine &l = askLines[i];
    int h = askLineH(l.kind);
    if (y >= ASK_TOP && y + h <= ASK_BOT + 1) {                   // only whole lines
      int base = y + h - 5;
      if (l.kind == AL_YOU || l.kind == AL_AI) {
        const char *s = l.kind == AL_YOU ? "You" : ASK_PROV_NAME[askProv];
        canvas.setFont(&FreeSansBold9pt7b);
        canvas.setCursor(ASK_TXT_X, base - 1);
        canvas.print(s);
        canvas.drawFastHLine(ASK_TXT_X, base + 2, askTextW(s) + 2, 1);
        if (l.kind == AL_YOU && askNTurns > 1) {                  // turn number on the right
          char b[16]; snprintf(b, sizeof(b), "%d/%d", l.turn + 1, askNTurns);
          canvas.setFont(&FreeSans9pt7b);
          canvas.setCursor(W - 14 - askTextW(b), base - 1); canvas.print(b);
        }
      } else if (l.kind == AL_NOTE) {
        u8g2.setFont(ASK_FONT);
        const char *s = l.turn < 0 ? askStop.c_str()
                      : askTurns[l.turn].failed ? "(no answer)" : (askState == AS_WAITING ? "Thinking ..." : "");
        u8g2.drawUTF8(ASK_TXT_X, base, s);
      } else if (l.kind != AL_GAP) {
        const String &src = askLineSrc(l);
        char buf[256];
        int n = min((int)l.len, (int)sizeof(buf) - 1);
        if (l.start + n <= (int)src.length()) {
          memcpy(buf, src.c_str() + l.start, n); buf[n] = 0;
          u8g2.setFont(ASK_FONT);
          u8g2.drawUTF8(ASK_TXT_X + (l.kind == AL_Q ? 8 : 0), base, buf);
        }
      }
    }
    y += h;
  }
  int ms = askMaxScroll();                                          // scroll bar
  if (ms > 0) {
    int ah = ASK_BOT - ASK_TOP, bh = max(16, ah * ah / max(1, askTotalH));
    int by = ASK_TOP + (ah - bh) * askScroll / ms;
    canvas.fillRect(W - 4, by, 3, bh, 1);
  }
}

static void askDrawEmpty()
{
  canvas.setFont(&FreeSansBold12pt7b);
  if (askKeysOk()) {
    askCentered("Hold the button and ask", 92);
    u8g2.setFontMode(1); u8g2.setForegroundColor(1);
    askU8Centered("Release it when you're done.", 130);
    askU8Centered(cfg.askVoice ? "Or just start talking: it listens for your voice." : "Follow-up questions keep the conversation.", 154);
    askU8Centered("Double press: switch Claude / ChatGPT", 190);
    askU8Centered("Triple press: start a new chat", 212);
  } else {
    askCentered("Add your API keys first", 92);
    u8g2.setFontMode(1); u8g2.setForegroundColor(1);
    askU8Centered("Go to the System screen and hold the", 130);
    askU8Centered("button for 2 s, then scan the QR code.", 152);
    askU8Centered(askProv ? "Needed: OpenAI API key." : "Needed: Claude key + OpenAI key (speech).", 186);
    askU8Centered("Or add claude_key / openai_key to config.txt.", 208);
  }
  if (askErr.length()) {
    String e = askClean(askErr);
    u8g2.setFont(ASK_FONT);
    while (e.length() > 4 && u8g2.getUTF8Width(e.c_str()) > W - 16) e.remove(e.length() - 1);
    askU8Centered(e.c_str(), 250);
  }
}

static void askDrawReview()
{
  canvas.setFont(&FreeSansBold12pt7b);
  canvas.setCursor(ASK_TXT_X, ASK_TOP + 24); canvas.print("You said:");
  askNLines = 0; askTotalH = 0;
  askWrap(askPending, AL_ERR, 0);                                  // (wrap only; lines point into askPending)
  u8g2.setFontMode(1); u8g2.setForegroundColor(1); u8g2.setFont(ASK_FONT);
  int y = ASK_TOP + 52;
  const char *p = askPending.c_str();
  for (int i = 0; i < askNLines && y < ASK_BOT - 30; i++) {
    const AskLine &l = askLines[i];
    if (l.kind == AL_GAP) { y += 9; continue; }
    char buf[256]; int n = min((int)l.len, 255);
    memcpy(buf, p + l.start, n); buf[n] = 0;
    u8g2.drawUTF8(ASK_TXT_X + 8, y, buf);
    y += 20;
  }
  askNLines = 0;
  String h = askNTurns ? String("Sent as a follow-up to this chat ") : String("Sending to ") + ASK_PROV_NAME[askProv] + " ";
  long left = (long)ASK_REVIEW_MS - (long)(millis() - askReviewAt);
  h += "in " + String(max(0L, left + 999) / 1000) + " s";
  u8g2.drawUTF8(ASK_TXT_X, ASK_BOT - 8, h.c_str());
}

void askDraw()
{
  askNeedRedraw = false;
  askLastDraw = millis();
  canvas.fillScreen(0);
  canvas.setTextWrap(false);
  canvas.setTextColor(1);
  if (askState == AS_REVIEW) askDrawReview();
  else if (askNTurns == 0) askDrawEmpty();
  else {
    askLayout();
    if (askFollow) askScroll = askMaxScroll();
    askScroll = constrain(askScroll, 0, askMaxScroll());
    askDrawConversation();
  }
  canvas.fillRect(0, 0, W, ASK_HDR_H, 0);
  askDrawHeader();
  static const char *dots[] = {"", ".", "..", "..."};
  String f;
  switch (askState) {
    case AS_REVIEW: f = "Press: cancel"; break;
    case AS_WAITING:
    case AS_STREAMING:
      f = String(ASK_PROV_NAME[askProv]) + (askState == AS_WAITING ? " is thinking" : " is writing") + dots[(millis() / 700) % 4] + "   Press: stop";
      break;
    default: f = askNTurns ? "Hold: follow-up   2x: switch AI   3x: new chat" : "Hold: talk   Press: next screen"; break;
  }
  askDrawFooter(f.c_str());
  pushCanvasToRLCD(false);
}

// A full-screen message while something blocking runs
static void askDrawStatus(const char *l1, const char *l2)
{
  canvas.fillScreen(0);
  canvas.setTextColor(1);
  askDrawHeader();
  canvas.setFont(&FreeSansBold18pt7b);
  askCentered(l1, 140);
  if (l2) { u8g2.setFontMode(1); u8g2.setForegroundColor(1); askU8Centered(l2, 182); }
  pushCanvasToRLCD(false);
}

// ============================================================================
//  Sound and recording (ES7210 microphone through the codec, 16 kHz mono)
// ============================================================================
static void askBeep(int hz, int ms)
{
  if (!cfg.askBeep || !codecport) return;
  static int16_t tone[ASK_FRAME];
  int total = ASK_RATE * ms / 1000, done = 0;
  float ph = 0, step = 2 * PI * hz / ASK_RATE;
  while (done < total) {
    int n = min(ASK_FRAME, total - done);
    for (int i = 0; i < n; i++) {
      float env = min(1.0f, min((done + i) / 160.0f, (total - done - i) / 160.0f));   // 10 ms fade in/out
      tone[i] = (int16_t)(sinf(ph) * 9000 * env); ph += step;
    }
    codecport->CodecPort_PlayWrite(tone, n * 2);
    done += n;
  }
}

static bool askAlloc()
{
  if (!askPcm) askPcm = (int16_t *)heap_caps_malloc(ASK_RATE * ASK_MAX_SEC * 2, MALLOC_CAP_SPIRAM);
  if (!askRing) askRing = (int16_t *)heap_caps_malloc(ASK_FRAME * ASK_RING_FRAMES * 2, MALLOC_CAP_SPIRAM);
  return askPcm && askRing;
}

static int askFrameRms(const int16_t *f, int n)
{
  long long sum = 0;
  for (int i = 0; i < n; i++) sum += (long long)f[i] * f[i];
  return (int)sqrtf((float)sum / n);
}

// hold = true: record while KEY is held. hold = false: voice-triggered, the
// frames that triggered it are already in askRing; stops after a pause.
static bool askRecord(bool hold)
{
  askErr = "";
  if (!askAlloc()) { askErr = "Not enough memory for recording."; return false; }
  askSamples = 0;
  if (!hold) {                                                    // pre-roll: the words that triggered it
    for (int k = 0; k < askRingFill; k++) {
      int idx = (askRingPos - askRingFill + k + ASK_RING_FRAMES) % ASK_RING_FRAMES;
      memcpy(askPcm + askSamples, askRing + idx * ASK_FRAME, ASK_FRAME * 2);
      askSamples += ASK_FRAME;
    }
  }
  askDrawStatus("Listening ...", hold ? "Release the button when you're done" : "Speak now - it stops after a pause");
  if (hold) askBeep(880, 90);
  int maxSamples = ASK_RATE * (hold ? ASK_MAX_SEC : ASK_VAD_MAX_SEC);
  int quietMs = 0, upFrames = 0;
  unsigned long t0 = millis();
  static int16_t fr[ASK_FRAME];
  while (askSamples < maxSamples) {
    codecport->CodecPort_EchoRead(fr, sizeof(fr));
    int n = min(ASK_FRAME, maxSamples - askSamples);
    memcpy(askPcm + askSamples, fr, n * 2);
    askSamples += n;
    if (hold) {
      if (digitalRead(BUTTON_PIN) == HIGH) { if (++upFrames >= 2) break; }   // released (2 frames = debounce)
      else upFrames = 0;
    } else {
      if (askFrameRms(fr, ASK_FRAME) < RMS_THRESHOLD / 2) quietMs += 64; else quietMs = 0;
      if (quietMs >= 1300 && millis() - t0 > 800) break;
      if (digitalRead(BUTTON_PIN) == LOW) { btnFlush(); break; }     // a press ends it early (and is used up)
    }
  }
  askBeep(660, 90);
  askRingFill = 0; askVadCount = 0;
  float sec = askSamples / (float)ASK_RATE;
  long peak = 0;
  for (int i = 0; i < askSamples; i++) peak = max(peak, (long)abs(askPcm[i]));
  Serial.printf("[ask] recorded %.1f s, peak %ld\n", sec, peak);
  if (peak < 40) { askErr = "No sound from the microphone."; return false; }
  if (sec < 0.6f) { askErr = "Too short: hold the button while you speak."; return false; }
  return true;
}

// ============================================================================
//  Speech to text (OpenAI) -- blocking
// ============================================================================
static void askWavHeader(uint8_t *h, uint32_t dataBytes)
{
  auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o + 1] = v >> 8; h[o + 2] = v >> 16; h[o + 3] = v >> 24; };
  memcpy(h, "RIFF", 4); u32(4, 36 + dataBytes); memcpy(h + 8, "WAVEfmt ", 8);
  u32(16, 16); h[20] = 1; h[21] = 0; h[22] = 1; h[23] = 0;           // PCM, mono
  u32(24, ASK_RATE); u32(28, ASK_RATE * 2); h[32] = 2; h[33] = 0; h[34] = 16; h[35] = 0;
  memcpy(h + 36, "data", 4); u32(40, dataBytes);
}

// One upload to /v1/audio/transcriptions. Returns the HTTP status (0 = no reply).
static int askTranscribeWith(const char *model, String &out)
{
  uint8_t wavHdr[44];
  askWavHeader(wavHdr, askSamples * 2);
  uint32_t audioBytes = 44 + askSamples * 2;
  const String bnd = "----rlcdclock7f3a9c";
  String pre = "--" + bnd + "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n" + model + "\r\n"
               "--" + bnd + "\r\nContent-Disposition: form-data; name=\"prompt\"\r\n\r\n"
               "A question asked to a desk clock in Singapore. Singapore English; local place names "
               "such as Toa Payoh, Jurong, Bukit Timah, Tampines, MRT, hawker centre.\r\n"
               "--" + bnd + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\n"
               "Content-Type: audio/wav\r\n\r\n";
  String post = "\r\n--" + bnd + "--\r\n";
  AskHttp *h = new AskHttp();
  int status = 0;
  if (h->open("api.openai.com")) {
    String req = String("POST /v1/audio/transcriptions HTTP/1.1\r\nHost: api.openai.com\r\n") +
                 "Authorization: Bearer " + cfg.openaiKey + "\r\n" +
                 "Content-Type: multipart/form-data; boundary=" + bnd + "\r\n" +
                 "Content-Length: " + String(pre.length() + audioBytes + post.length()) + "\r\n" +
                 "Connection: close\r\n\r\n";
    bool sent = h->writeStr(req) && h->writeStr(pre) && h->writeAll(wavHdr, 44) &&
                h->writeAll((const uint8_t *)askPcm, askSamples * 2) && h->writeStr(post);
    if (sent && h->readHeaders(60000)) {
      status = h->status;
      String body = h->readBody();
      if (status == 200) {
        JsonDocument d;
        if (!deserializeJson(d, body)) { out = d["text"] | ""; out.trim(); askErr = ""; }
        else { askErr = "Transcription reply not understood."; status = -1; }
      } else {
        askErr = "Speech-to-text: " + askApiError(body, status);
        if (status == 401) askErr = "OpenAI key rejected: check it on the setup page.";
        Serial.printf("[ask] %s: HTTP %d %s\n", model, status, body.c_str());
      }
    } else askErr = sent ? "No reply from OpenAI." : "Upload to OpenAI failed.";
  } else askErr = "Can't reach api.openai.com securely.";
  h->close();
  delete h;
  return status;
}

static bool askTranscribe(String &out)
{
  if (!cfg.openaiKey[0]) { askErr = "No OpenAI API key yet (needed for speech-to-text)."; return false; }
  askDrawStatus("Speech to text ...", (String("OpenAI ") + ASK_STT_MODELS[askSttModel]).c_str());
  if (!connectWiFi()) { askErr = "No WiFi connection."; return false; }
  int status = askTranscribeWith(ASK_STT_MODELS[askSttModel], out);
  // model not available (retired, or not on this account): try the other one
  if (status == 400 || status == 403 || status == 404) {
    askSttModel ^= 1;
    Serial.printf("[ask] trying speech-to-text model %s\n", ASK_STT_MODELS[askSttModel]);
    status = askTranscribeWith(ASK_STT_MODELS[askSttModel], out);
  }
  bool ok = status == 200;
  if (ok) {
    askLoadUsage();
    askMonCost += askSamples / (float)ASK_RATE / 60.0f * ASK_STT_PER_MIN;
    askSaveUsage();
    if (!out.length()) { askErr = "Nothing was heard. Try again a little closer."; ok = false; }
  }
  Serial.printf("[ask] transcript: %s\n", out.c_str());
  return ok;
}

// ============================================================================
//  Claude / ChatGPT (streamed)
// ============================================================================
static String askContextLine()
{
  time_t now = time(nullptr); struct tm t; localtime_r(&now, &t);
  char tb[32] = "unknown time";
  if (now > 1700000000) strftime(tb, sizeof(tb), "%a %d %b %Y, %H:%M", &t);
  char b[200];
  snprintf(b, sizeof(b), "[%s. Weather (2-hour forecast): %s, %.1f C, humidity %d%%]", tb, forecast, temp, (int)humidity);
  return String(b);
}

static void askFinishStream(const char *why)
{
  if (askHttp) { askHttp->close(); delete askHttp; askHttp = nullptr; }
  if (askNTurns) {
    AskTurn &t = askTurns[askNTurns - 1];
    t.done = true;
    if (!t.a.length()) t.failed = true;
  }
  float pin = ASK_PRICE_IN[cfg.askModel], pout = ASK_PRICE_OUT[cfg.askModel];
  if (askProv == 1) gptPrice(cfg.gptModel, pin, pout);
  float cost = askInTok / 1e6f * pin + askOutTok / 1e6f * pout;
  askMonCost += cost;
  askSaveUsage();
  Serial.printf("[ask] done (%s): in %ld, out %ld tokens, ~US$%.4f\n", why, askInTok, askOutTok, cost);
  askState = AS_IDLE;
  askFollow = false;
  askScroll = -1;                                                  // -> start of the newest turn (askLoop)
  askPageAt = millis();
  askNeedRedraw = true;
}

static void askSend(const String &q)
{
  askErr = ""; askStop = "";
  if (askProv == 0 && !cfg.claudeKey[0]) { askErr = "No Claude API key yet: add it on the setup page."; askNeedRedraw = true; return; }
  if (askProv == 1 && !cfg.openaiKey[0]) { askErr = "No OpenAI API key yet: add it on the setup page."; askNeedRedraw = true; return; }
  askLoadUsage();
  if (askDayCount >= cfg.askDaily) { askErr = "Today's question limit is reached (change it on the setup page)."; askNeedRedraw = true; return; }
  if (askNTurns == ASK_MAX_TURNS) {                               // forget the oldest pair
    for (int i = 1; i < ASK_MAX_TURNS; i++) askTurns[i - 1] = askTurns[i];
    askNTurns--;
    askForgetClean();
  }
  AskTurn &t = askTurns[askNTurns++];
  t.q = q; t.apiQ = askContextLine() + "\n" + q; t.a = ""; t.done = false; t.failed = false;
  askCleanSrcLen[askNTurns - 1] = -1;

  String who = ASK_PROV_NAME[askProv];
  askDrawStatus((String("Asking ") + who + " ...").c_str(), askProv ? cfg.gptModel : ASK_MODEL_ID[cfg.askModel]);
  if (!connectWiFi()) { askErr = "No WiFi connection."; t.done = true; t.failed = true; askNeedRedraw = true; return; }

  JsonDocument d;
  String sys = String("You are ") + who + ", " + ASK_SYSTEM;
  bool fallbacks = false;
  JsonArray msgs = d["messages"].to<JsonArray>();
  if (askProv == 0) {                                              // Claude (Anthropic Messages API)
    d["model"] = ASK_MODEL_ID[cfg.askModel];
    d["max_tokens"] = 4096;
    d["stream"] = true;
    d["system"] = sys;
    d["output_config"]["effort"] = ASK_EFFORT[cfg.askEffort];
    fallbacks = cfg.askModel != 2;                                 // Haiku has no server-side fallback
    if (fallbacks) d["fallbacks"] = "default";
  } else {                                                         // ChatGPT (OpenAI Chat Completions API)
    d["model"] = cfg.gptModel;
    d["max_completion_tokens"] = 4096;
    d["stream"] = true;
    d["stream_options"]["include_usage"] = true;
    if (gptReasoning(cfg.gptModel)) d["reasoning_effort"] = ASK_EFFORT[cfg.gptEffort];
    JsonObject s0 = msgs.add<JsonObject>(); s0["role"] = "system"; s0["content"] = sys;
  }
  for (int i = 0; i < askNTurns - 1; i++) {                       // the conversation so far, as plain text
    if (!askTurns[i].a.length() || askTurns[i].failed) continue;
    JsonObject u = msgs.add<JsonObject>(); u["role"] = "user"; u["content"] = askTurns[i].apiQ;
    JsonObject a = msgs.add<JsonObject>(); a["role"] = "assistant"; a["content"] = askTurns[i].a;
  }
  JsonObject u = msgs.add<JsonObject>(); u["role"] = "user"; u["content"] = t.apiQ;
  String body; serializeJson(d, body);
  d.clear();

  askHttp = new AskHttp();
  askInTok = askOutTok = 0;
  bool ok = false;
  const char *host = askProv ? "api.openai.com" : "api.anthropic.com";
  if (askHttp->open(host)) {
    String req;
    if (askProv == 0)
      req = String("POST /v1/messages HTTP/1.1\r\nHost: api.anthropic.com\r\n") +
            "x-api-key: " + cfg.claudeKey + "\r\n" +
            "anthropic-version: 2026-10-21\r\n" +
            (fallbacks ? "anthropic-beta: server-side-fallback-2026-07-01\r\n" : "");
    else
      req = String("POST /v1/chat/completions HTTP/1.1\r\nHost: api.openai.com\r\n") +
            "Authorization: Bearer " + cfg.openaiKey + "\r\n";
    req += String("content-type: application/json\r\n") +
           "Content-Length: " + String(body.length()) + "\r\n" +
           "Connection: close\r\n\r\n";
    if (askHttp->writeStr(req) && askHttp->writeStr(body) && askHttp->readHeaders(60000)) {
      if (askHttp->status == 200) ok = true;
      else {
        String eb = askHttp->readBody();
        askErr = who + ": " + askApiError(eb, askHttp->status);
        if (askHttp->status == 401) askErr = (askProv ? String("OpenAI") : String("Claude")) + " key rejected: check it on the setup page.";
        Serial.printf("[ask] HTTP %d: %s\n", askHttp->status, eb.c_str());
      }
    } else askErr = "No reply from " + who + ".";
  } else askErr = String("Can't reach ") + host + " securely.";
  if (!ok) {
    askHttp->close(); delete askHttp; askHttp = nullptr;
    t.done = true; t.failed = true;
    askState = AS_IDLE;
    askNeedRedraw = true;
    return;
  }
  askDayCount++; askSaveUsage();
  askState = AS_WAITING; askFollow = true;
  askLine = ""; askLastByte = millis();
  askNeedRedraw = true;
}

// One "data:" line of Claude's event stream
static void askOnEvent(const String &json)
{
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  const char *type = d["type"] | "";
  if (!strcmp(type, "message_start")) {
    askInTok = d["message"]["usage"]["input_tokens"] | 0L;
  } else if (!strcmp(type, "content_block_delta")) {
    const char *dt = d["delta"]["type"] | "";
    if (!strcmp(dt, "text_delta")) {
      askTurns[askNTurns - 1].a += (const char *)(d["delta"]["text"] | "");
      askState = AS_STREAMING;
    }
  } else if (!strcmp(type, "message_delta")) {
    askOutTok = d["usage"]["output_tokens"] | askOutTok;
    const char *sr = d["delta"]["stop_reason"] | "";
    if (!strcmp(sr, "refusal")) askStop = "(Claude declined to answer this one.)";
    else if (!strcmp(sr, "max_tokens")) askStop = "(the reply was cut off: too long)";
  } else if (!strcmp(type, "message_stop")) {
    askFinishStream("end");
  } else if (!strcmp(type, "error")) {
    askErr = String("Claude: ") + (const char *)(d["error"]["message"] | "stream error");
    askFinishStream("error");
  }
}

// One "data:" line of OpenAI's stream (Chat Completions)
static void askOnEventOAI(const String &json)
{
  if (json.startsWith("[DONE]")) { askFinishStream("end"); return; }
  JsonDocument d;
  if (deserializeJson(d, json)) return;
  if (d["error"].is<JsonObject>()) {
    askErr = String("ChatGPT: ") + (const char *)(d["error"]["message"] | "stream error");
    askFinishStream("error");
    return;
  }
  JsonVariant c = d["choices"][0];
  if (!c.isNull()) {
    const char *txt = c["delta"]["content"] | "";
    if (txt[0]) { askTurns[askNTurns - 1].a += txt; askState = AS_STREAMING; }
    const char *fr = c["finish_reason"] | "";
    if (!strcmp(fr, "length")) askStop = "(the reply was cut off: too long)";
    else if (!strcmp(fr, "content_filter")) askStop = "(ChatGPT declined to answer this one.)";
  }
  if (d["usage"].is<JsonObject>()) {
    askInTok = d["usage"]["prompt_tokens"] | askInTok;
    askOutTok = d["usage"]["completion_tokens"] | askOutTok;
  }
}

static void askStreamTimers()
{
  if (!askHttp) return;
  int budget = 4096;
  while (askHttp && budget--) {
    int c = askHttp->readByte(0);
    if (c == -1) break;
    if (c == -2) { askFinishStream("closed"); return; }
    askLastByte = millis();
    if (c == '\n') {
      if (askLine.startsWith("data:")) {
        String data = askLine.substring(askLine.charAt(5) == ' ' ? 6 : 5);
        if (askProv == 1) askOnEventOAI(data); else askOnEvent(data);
      }
      askLine = "";
    } else if (c != '\r' && askLine.length() < 8192) askLine += (char)c;
  }
  if (askHttp && millis() - askLastByte > 90000) { askErr = String(ASK_PROV_NAME[askProv]) + " stopped responding."; askFinishStream("timeout"); return; }
  if (millis() - askLastDraw > 900) askNeedRedraw = true;         // the RLCD redraws in full: ~1 per second
}

// ============================================================================
//  Voice trigger (V2 behaviour): listen while idle, start when it hears speech
// ============================================================================
static bool askListenIdle()
{
  if (!askAlloc()) return false;
  int16_t *fr = askRing + askRingPos * ASK_FRAME;
  codecport->CodecPort_EchoRead(fr, ASK_FRAME * 2);
  askRingPos = (askRingPos + 1) % ASK_RING_FRAMES;
  if (askRingFill < ASK_RING_FRAMES) askRingFill++;
  if (askFrameRms(fr, ASK_FRAME) > RMS_THRESHOLD) askVadCount++; else askVadCount = 0;
  return askVadCount >= TRIGGER_FRAMES;
}

// ============================================================================
//  Screen hooks (called from the .ino)
// ============================================================================

void askEnter()
{
  askLoadUsage();
  askNeedRedraw = true;
  askRingFill = 0; askVadCount = 0;
}

void askLeave()
{
  if (askHttp) { askStop = "(stopped)"; askFinishStream("left screen"); }
  if (askState == AS_REVIEW) { askState = AS_IDLE; askPending = ""; }
}

static void askTalk(bool hold)
{
  if (!cfg.openaiKey[0]) {
    askErr = "Add your OpenAI API key (speech-to-text) first.";
    while (hold && digitalRead(BUTTON_PIN) == LOW) delay(10);
    askNeedRedraw = true;
    return;
  }
  String text;
  if (askRecord(hold) && askTranscribe(text)) {
    askPending = text;
    askState = AS_REVIEW;
    askReviewAt = millis();
  }
  askNeedRedraw = true;
}

// Returns true when a single press should move on to the next screen
bool askLoop(int ev)
{
  bool next = false;
  if (askHttp) askStreamTimers();
  switch (askState) {
    case AS_IDLE:
      if (ev == BTN_HOLD) askTalk(true);
      else if (ev == BTN_CLICK1) next = true;
      else if (ev == BTN_CLICK2) {                                 // switch Claude <-> ChatGPT
        askProv ^= 1; askErr = String("Switched to ") + ASK_PROV_NAME[askProv] + "."; askStop = ""; askFollow = true; askForgetClean();
        askNeedRedraw = true;
      } else if (ev == BTN_CLICK3) {                               // new chat
        for (auto &t : askTurns) { t.q = ""; t.apiQ = ""; t.a = ""; }
        askNTurns = 0; askErr = "New chat started."; askStop = ""; askScroll = 0; askFollow = true; askForgetClean();
        askNeedRedraw = true;
      } else if (ev == BTN_NONE && cfg.askVoice && askKeysOk() && !btnBusy() && askListenIdle()) {
        askTalk(false);
      }
      // long answer: page through the newest turn
      if (askState == AS_IDLE && askNTurns && !askNeedRedraw && askMaxScroll() > askLastTurnY &&
          millis() - askPageAt > ASK_PAGE_MS) {
        askPageAt = millis();
        int page = ASK_BOT - ASK_TOP - 40;
        askScroll = askScroll >= askMaxScroll() ? askLastTurnY : min(askMaxScroll(), askScroll + page);
        askNeedRedraw = true;
      }
      break;
    case AS_REVIEW:
      if (ev == BTN_CLICK1 || ev == BTN_CLICK2 || ev == BTN_CLICK3 || ev == BTN_HOLD) {
        askState = AS_IDLE; askPending = ""; askErr = "Cancelled."; askNeedRedraw = true;
      } else if (millis() - askReviewAt >= ASK_REVIEW_MS) {
        askState = AS_IDLE;
        String q = askPending; askPending = "";
        askSend(q);
      } else if (millis() - askLastDraw > 1000) askNeedRedraw = true;
      break;
    case AS_WAITING:
    case AS_STREAMING:
      if (ev == BTN_CLICK1 || ev == BTN_CLICK2 || ev == BTN_CLICK3) { askStop = "(stopped)"; askFinishStream("stopped"); }
      break;
  }
  if (askNeedRedraw) {
    if (askScroll < 0) {                                           // just finished: show the newest turn
      askLayout();
      askScroll = min(askLastTurnY, askMaxScroll());
    }
    askDraw();
  }
  return next;
}
