# Waveshare ESP32-S3 RLCD 4.2" clock - V3

V3 builds on V2 (settings in `config.txt` on the SD card) and brings over two features from the
[LilyGo T4-S3 SmartClock](https://github.com/usmandroid/Lilygo_T4-S3_SmartClock):

1. **Ask AI with Claude and ChatGPT, as a conversation.** Follow-up questions keep the context.
2. **WiFi setup by QR code** from a new **System** screen, so the WiFi network (and the API keys) can be
   changed from a phone without editing the SD card.

Screens (press the KEY button to go to the next one):
**Clock → Bus → Trivia → Ask AI → System → Clock**

## Ask AI

| Button on the Ask AI screen | What it does |
|---|---|
| Hold | Talk while holding; release to stop (up to 30 s) |
| (just speak) | With `ask_voice_trigger=1` recording starts on its own and stops after a pause, as in V2 |
| Press | Next screen; while an answer is coming in, stops it |
| Double press | Switch between **Claude** and **ChatGPT** (each keeps its own conversation) |
| Triple press | New chat |

* Your speech goes to OpenAI speech-to-text (`gpt-transcribe`, falling back to `gpt-4o-mini-transcribe`), then "You said: ..." shows for
  2.5 s (press to cancel), then the answer streams onto the screen.
* Ask again and it's sent as a **follow-up**: the last 10 questions and answers of that tab go with it.
  Long answers page by themselves every 7 s.
* Each question carries the clock's time and the NEA weather, so "do I need an umbrella?" works.
* **Claude** (Anthropic Messages API, streamed): Claude **Opus 5.5** (default), **Sonnet 5.5** or
  **Haiku 5.5**, effort low / medium / high. Opus and Sonnet use server-side fallbacks.
* **ChatGPT** (OpenAI Chat Completions, streamed): any model ID, default **gpt-6-luna**
  (suggestions gpt-6.1-terra, gpt-6.2-sol, gpt-6.2-astra). Effort is sent only to reasoning models.
* The header shows the model, today's questions / daily limit, and an estimate of this month's spend.
* Chinese answers display too (WenQuanYi font); markdown and emoji are stripped.
* Keys: the OpenAI key is always needed (speech-to-text); the Claude key only for the Claude tab.
  Use a Claude Console workspace with a monthly spend limit and an OpenAI project budget.

## Ask AI models: V2 (before) and V3 (after)

| Job | V2 (before) | V3 (after) |
|---|---|---|
| Speech-to-text | OpenAI `gpt-4o-mini-transcribe` | OpenAI `gpt-transcribe`; falls back to `gpt-4o-mini-transcribe` if the account can't use it |
| Answer (OpenAI) | `gpt-4.1-nano`, fixed in code (`gpt-4o-mini` as the commented-out alternative) | ChatGPT tab: any model ID, default `gpt-6-luna` (suggested: `gpt-6.1-terra`, `gpt-6.2-sol`, `gpt-6.2-astra`), effort low/medium/high |
| Answer (Anthropic) | none | Claude tab: Claude Opus 5.5 (default), Sonnet 5.5 or Haiku 5.5, effort low/medium/high |
| Conversation | one question at a time, answer cut to 1-2 sentences (`max_tokens` 60) | follow-ups keep the last 10 questions and answers per tab; answers up to about 80 words |

**Retirement of the V2 models** (OpenAI deprecations page, as of December 2026):

* `gpt-4.1-nano` was **shut down on 23 Oct 2026** (replacement named by OpenAI: `gpt-5.6-luna`).
  **V2's Ask AI no longer gets answers.** Moving to V3 (or changing `gpt_model` in V2's code) is required.
* `gpt-4o-mini` shuts down on **14 Jan 2027** (replacement: `gpt-6-luna`, V3's default).
* `gpt-4o-mini-transcribe` and `whisper-1` shut down on **26 Feb 2027** (replacements: `gpt-transcribe`
  or `gpt-live-transcribe`). V3 already uses `gpt-transcribe`.
* `gpt-5-mini` was shut down on 11 Dec 2026, so it is no longer suggested on the setup page.

Check https://developers.openai.com/api/docs/deprecations for the current dates.

## WiFi setup by QR code

On the **System** screen hold the button for **2 s** (it also opens by itself at boot when no WiFi
network can be joined):

1. Scan the **left** QR code with the phone camera to join the clock's own hotspot `RLCD-Setup-XXXX`.
2. Scan the **right** QR code to open the setup page (the PIN is in the link; many phones open the page
   by themselves after joining).
3. Tap your network in the list, type its password, optionally add API keys / models / bus stops, and
   press **Save and connect**. The clock joins the network and shows the result; if it can't, setup opens
   again with a message.

Press the button to close setup (it also closes after 15 min). Values saved from the phone are kept in
flash and **override `config.txt`** until you press **Forget phone settings** on the page.

## config.txt

Same keys as V2, plus (all optional):

```
claude_key=...            # Anthropic API key
claude_model=opus         # opus | sonnet | haiku
claude_effort=low         # low | medium | high
gpt_model=gpt-6-luna      # any OpenAI model ID
gpt_effort=low            # low | medium | high
ask_provider=claude       # tab shown first: claude | chatgpt
ask_daily=40              # questions per day, both tabs
ask_voice_trigger=1       # 1 = start recording when you speak, 0 = hold the button only
ask_beep=1                # beep when recording starts / stops
```

## Build

Arduino IDE with the ESP32 core 3.x (tested to compile with 3.3.13), board **ESP32S3 Dev Module**,
PSRAM **OPI PSRAM**, Flash **16MB**, a partition scheme with a ≥3 MB app. Libraries: Adafruit GFX,
U8g2_for_Adafruit_GFX, **ArduinoJson 7**.
