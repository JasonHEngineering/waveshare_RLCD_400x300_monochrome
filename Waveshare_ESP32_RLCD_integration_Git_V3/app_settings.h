// ============================================================================
//  Live settings  (included from the .ino)
//
//  Where the values come from, in this order (later wins):
//    1. built-in defaults below
//    2. /sdcard/config.txt  (key=value lines, same file as V2 plus new keys)
//    3. values saved from the phone setup page (QR code), kept in flash (NVS
//       namespace "cfg") until "Forget phone settings" is pressed there
//
//  config.txt keys (all optional):
//    wifi_ssid1, wifi_pass1, wifi_ssid2, wifi_pass2
//    LTA_mall_apiKey, busStopCode_one, busStopCode_two,
//    bus_stop_name_one, bus_stop_name_two
//    openai_key            OpenAI key: speech-to-text, and the ChatGPT tab
//    claude_key            Anthropic key: the Claude tab
//    claude_model          opus | sonnet | haiku           (default opus)
//    claude_effort         low | medium | high             (default low)
//    gpt_model             any OpenAI model ID             (default gpt-6-luna)
//    gpt_effort            low | medium | high             (default low)
//    ask_provider          claude | chatgpt                (tab shown first)
//    ask_daily             questions per day, both tabs    (default 40)
//    ask_voice_trigger     1 = start recording when you speak (V2 behaviour), 0 = button only
//    ask_beep              1 = short beep when recording starts / stops
// ============================================================================
#pragma once
#include <Preferences.h>

struct Settings {
  char ssid1[33], pass1[65], ssid2[33], pass2[65];
  char ltaKey[64];
  char bus1Code[8], bus1Name[32], bus2Code[8], bus2Name[32];
  char claudeKey[160];
  char openaiKey[220];
  uint8_t askModel;        // 0 Opus 5.5, 1 Sonnet 5.5, 2 Haiku 5.5
  uint8_t askEffort;       // 0 low, 1 medium, 2 high
  char gptModel[40];       // OpenAI model ID
  uint8_t gptEffort;       // 0 low, 1 medium, 2 high (reasoning models only)
  uint8_t askProv;         // first tab: 0 Claude, 1 ChatGPT
  uint8_t askDaily;        // questions per day (local safety limit)
  bool askVoice;           // voice-activated recording
  bool askBeep;            // beeps around recording
};
Settings cfg;
bool cfgFromPhone = false;          // something was saved from the phone page

static void copyStr(char *dst, size_t n, const char *src) { snprintf(dst, n, "%s", src ? src : ""); }

static int effortFromText(const char *v, int cur)
{
  if (!strcasecmp(v, "low") || !strcmp(v, "0")) return 0;
  if (!strcasecmp(v, "medium") || !strcmp(v, "1")) return 1;
  if (!strcasecmp(v, "high") || !strcmp(v, "2")) return 2;
  return cur;
}

void settingsDefaults()
{
  memset(&cfg, 0, sizeof(cfg));
  cfg.askModel = 0;
  cfg.askEffort = 0;
  copyStr(cfg.gptModel, sizeof(cfg.gptModel), "gpt-6-luna");
  cfg.gptEffort = 0;
  cfg.askProv = 0;
  cfg.askDaily = 40;
  cfg.askVoice = true;
  cfg.askBeep = true;
}

// ---- config.txt on the SD card --------------------------------------------
static void trimInPlace(char *s)
{
  char *e = s + strlen(s);
  while (e > s && (e[-1] == ' ' || e[-1] == '\r' || e[-1] == '\t')) *--e = 0;
  char *b = s;
  while (*b == ' ' || *b == '\t') b++;
  if (b != s) memmove(s, b, strlen(b) + 1);
}

void settingsParseConfigText(char *data)
{
  char *save = nullptr;
  for (char *line = strtok_r(data, "\n", &save); line; line = strtok_r(nullptr, "\n", &save)) {
    char *eq = strchr(line, '=');
    if (!eq || line[0] == '#') continue;
    *eq = 0;
    char *k = line, *v = eq + 1;
    trimInPlace(k); trimInPlace(v);
    if      (!strcmp(k, "wifi_ssid1")) copyStr(cfg.ssid1, sizeof(cfg.ssid1), v);
    else if (!strcmp(k, "wifi_pass1")) copyStr(cfg.pass1, sizeof(cfg.pass1), v);
    else if (!strcmp(k, "wifi_ssid2")) copyStr(cfg.ssid2, sizeof(cfg.ssid2), v);
    else if (!strcmp(k, "wifi_pass2")) copyStr(cfg.pass2, sizeof(cfg.pass2), v);
    else if (!strcmp(k, "LTA_mall_apiKey")) copyStr(cfg.ltaKey, sizeof(cfg.ltaKey), v);
    else if (!strcmp(k, "openai_key")) copyStr(cfg.openaiKey, sizeof(cfg.openaiKey), v);
    else if (!strcmp(k, "claude_key")) copyStr(cfg.claudeKey, sizeof(cfg.claudeKey), v);
    else if (!strcmp(k, "busStopCode_one")) copyStr(cfg.bus1Code, sizeof(cfg.bus1Code), v);
    else if (!strcmp(k, "busStopCode_two")) copyStr(cfg.bus2Code, sizeof(cfg.bus2Code), v);
    else if (!strcmp(k, "bus_stop_name_one")) copyStr(cfg.bus1Name, sizeof(cfg.bus1Name), v);
    else if (!strcmp(k, "bus_stop_name_two")) copyStr(cfg.bus2Name, sizeof(cfg.bus2Name), v);
    else if (!strcmp(k, "claude_model")) {
      if (strcasestr(v, "opus") || !strcmp(v, "0")) cfg.askModel = 0;
      else if (strcasestr(v, "sonnet") || !strcmp(v, "1")) cfg.askModel = 1;
      else if (strcasestr(v, "haiku") || !strcmp(v, "2")) cfg.askModel = 2;
    }
    else if (!strcmp(k, "claude_effort")) cfg.askEffort = effortFromText(v, cfg.askEffort);
    else if (!strcmp(k, "gpt_model") && v[0]) copyStr(cfg.gptModel, sizeof(cfg.gptModel), v);
    else if (!strcmp(k, "gpt_effort")) cfg.gptEffort = effortFromText(v, cfg.gptEffort);
    else if (!strcmp(k, "ask_provider")) cfg.askProv = (strcasestr(v, "gpt") || strcasestr(v, "openai") || !strcmp(v, "1")) ? 1 : 0;
    else if (!strcmp(k, "ask_daily")) cfg.askDaily = constrain(atoi(v), 1, 250);
    else if (!strcmp(k, "ask_voice_trigger")) cfg.askVoice = atoi(v) != 0;
    else if (!strcmp(k, "ask_beep")) cfg.askBeep = atoi(v) != 0;
  }
}

// Reads config.txt from the mounted card (bounded, unlike SDPort_ReadFile)
bool settingsReadSdConfig(const char *path)
{
  FILE *f = fopen(path, "rb");
  if (!f) { Serial.printf("[cfg] %s not found\n", path); return false; }
  static char buf[4096];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = 0;
  settingsParseConfigText(buf);
  Serial.printf("[cfg] read %u bytes from %s\n", (unsigned)n, path);
  return true;
}

// ---- values saved from the phone --------------------------------------------
static void loadStr(Preferences &p, const char *key, char *dst, size_t n)
{
  if (p.isKey(key)) copyStr(dst, n, p.getString(key, "").c_str());
}

void settingsLoadNvs()
{
  Preferences p;
  if (!p.begin("cfg", true)) return;                 // nothing saved yet
  cfgFromPhone = p.getBool("saved", false);
  if (!cfgFromPhone) { p.end(); return; }
  loadStr(p, "s1", cfg.ssid1, sizeof(cfg.ssid1));
  loadStr(p, "p1", cfg.pass1, sizeof(cfg.pass1));
  loadStr(p, "s2", cfg.ssid2, sizeof(cfg.ssid2));
  loadStr(p, "p2", cfg.pass2, sizeof(cfg.pass2));
  loadStr(p, "lta", cfg.ltaKey, sizeof(cfg.ltaKey));
  loadStr(p, "b1c", cfg.bus1Code, sizeof(cfg.bus1Code));
  loadStr(p, "b1n", cfg.bus1Name, sizeof(cfg.bus1Name));
  loadStr(p, "b2c", cfg.bus2Code, sizeof(cfg.bus2Code));
  loadStr(p, "b2n", cfg.bus2Name, sizeof(cfg.bus2Name));
  loadStr(p, "ak", cfg.claudeKey, sizeof(cfg.claudeKey));
  loadStr(p, "ok", cfg.openaiKey, sizeof(cfg.openaiKey));
  loadStr(p, "gm", cfg.gptModel, sizeof(cfg.gptModel));
  cfg.askModel  = min(2, (int)p.getUChar("am", cfg.askModel));
  cfg.askEffort = min(2, (int)p.getUChar("ae", cfg.askEffort));
  cfg.gptEffort = min(2, (int)p.getUChar("ge", cfg.gptEffort));
  cfg.askProv   = min(1, (int)p.getUChar("ap", cfg.askProv));
  cfg.askDaily  = max(1, (int)p.getUChar("ad", cfg.askDaily));
  cfg.askVoice  = p.getBool("av", cfg.askVoice);
  cfg.askBeep   = p.getBool("ab", cfg.askBeep);
  p.end();
}

void settingsSave()
{
  Preferences p;
  if (!p.begin("cfg", false)) return;
  p.putBool("saved", true);
  p.putString("s1", cfg.ssid1);  p.putString("p1", cfg.pass1);
  p.putString("s2", cfg.ssid2);  p.putString("p2", cfg.pass2);
  p.putString("lta", cfg.ltaKey);
  p.putString("b1c", cfg.bus1Code); p.putString("b1n", cfg.bus1Name);
  p.putString("b2c", cfg.bus2Code); p.putString("b2n", cfg.bus2Name);
  p.putString("ak", cfg.claudeKey); p.putString("ok", cfg.openaiKey);
  p.putString("gm", cfg.gptModel);
  p.putUChar("am", cfg.askModel);  p.putUChar("ae", cfg.askEffort);
  p.putUChar("ge", cfg.gptEffort); p.putUChar("ap", cfg.askProv);
  p.putUChar("ad", cfg.askDaily);
  p.putBool("av", cfg.askVoice);   p.putBool("ab", cfg.askBeep);
  p.end();
  cfgFromPhone = true;
}

// Forget the phone values: back to config.txt (+ defaults)
void settingsClearNvs()
{
  Preferences p;
  if (p.begin("cfg", false)) { p.clear(); p.end(); }
  cfgFromPhone = false;
}

// Defaults -> config.txt -> phone values
void settingsLoadAll(const char *sdPath)
{
  settingsDefaults();
  settingsReadSdConfig(sdPath);
  settingsLoadNvs();
  Serial.printf("[cfg] WiFi 1 \"%s\", WiFi 2 \"%s\", Claude key %s, OpenAI key %s%s\n",
                cfg.ssid1, cfg.ssid2, cfg.claudeKey[0] ? "set" : "not set", cfg.openaiKey[0] ? "set" : "not set",
                cfgFromPhone ? " (phone settings in use)" : "");
}
