# Waveshare 4.2" RLCD - Monochrome Smart Clock


<img width="1412" height="994" alt="image" src="https://github.com/user-attachments/assets/17733e5d-e06e-40ba-b1f4-c91c242011e1" />


Smart clock using a ESP32-S3-RLCD-4.2 from Waveshare which is is a RLCD AIoT development board based on ESP32-S3, supporting Wi-Fi and BLE dual-mode communication. "Smart" features includes auto-sync of internet date/time, get buses arrival time, display random trivia, and ability to ask Claude or ChatGPT by voice, with follow-up questions (V3). 

Note that some of the contents are catered to that of Singapore's, such as date/time, temperature, humdity, weather and index PM2.5.

This is a programming package for a Waveshare ESP32-S3-RLCD-4.2. This is a monochrome Reflective LCD with no grey scale, which utilize surrounding light for the display. The contrast is in fact better in strong sunlight. In terms of power consumption, this is consuming more power than that of e-Ink, however, less power than that of traditional LCD. Overall, this is a very good display for balancing power consumption in outdoor use conditions.

The cons is mainly on the need to connect to WiFi for most of the functions here.

<<<<<<< HEAD
## Versions

* **Waveshare_ESP32_RLCD_integration_Git_V1** - passwords and API keys in the firmware.
* **Waveshare_ESP32_RLCD_integration_Git_V2** - passwords and API keys read from `config.txt` on the SD card.
* **Waveshare_ESP32_RLCD_integration_Git_V3** (latest) - adds:
  * **Ask AI with Claude and ChatGPT**, as a conversation: follow-up questions keep the context.
    Claude Opus 5.5 / Sonnet 5.5 / Haiku 5.5 and current OpenAI models (default gpt-6-luna), answers stream onto the screen.
  * **WiFi setup by QR code** from a new System screen: scan to join the clock's hotspot, scan again to open
    the setup page, pick your network and add API keys from the phone.
  * Hold-to-talk, double press to switch AI, triple press for a new chat; bus ETA of 0 shows "Arr".

  V2's answer model (gpt-4.1-nano) was retired by OpenAI on 23 Oct 2026, so V2's Ask AI no longer answers:
  use V3. See the V3 readme for the before/after model list.

=======
>>>>>>> 89251cf8ee4571af6ba35e85c3694253d6ce1264
More Details:

WordPress - 
https://jashuang1983.wordpress.com/waveshare-4-2-rlcd-customized-monochrome-smart-clock/\

GitHub - 
https://github.com/JasonHEngineering/waveshare_RLCD_400x300_monochrome


Affiliated Links:

Waveshare ESP32-S3-RLCD-4.2 -  https://s.click.aliexpress.com/e/_c4aUKL3J

Panasonic Rechargeable NCR18650B 3400mah 3.7V - 
https://s.shopee.sg/7pp3mnWVwj

JLCPCB/JLC3DP referral - 
https://jlcpcb.com/?from=KABI
