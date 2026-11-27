// Serial console on UART0, prompt "wt>" (ARCHITECTURE section 9; D13).
// M1 subset: info, stats, set/get (live, not saved until M5), rangetest, txcw, proto, reboot.
#include "wt_console.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_console.h"
#include "esp_check.h"
#include "esp_system.h"
#include "esp_log.h"
#include "app.h"
#include "radio.h"
#include "settings.h"
#include "audio_io.h"
#include "driver/gpio.h"

static const char *TAG = "console";

static void print_settings(const settings_t *s)
{
    int8_t p = 0;
    radio_get_tx_power(&p);
    printf("channel       %u (wifi ch %u, group 0x%04x)\n", s->channel, settings_wifi_channel(s), settings_group(s));
    printf("group_base    0x%04x\n", s->group_base);
    printf("phy_rate      %u (LR %s) via %s\n", s->phy_rate, s->phy_rate ? "500k" : "250k", radio_rate_api());
    printf("tx_power_qdbm %u set, %d read-back (%.2f dBm)\n", s->tx_power_qdbm, p, p / 4.0);
    printf("volume        %u (0..10)\n", s->volume);
    printf("mic_gain_db   %u dB (0..30)\n", s->mic_gain_db);
    printf("ptt_mode      %u (%s)\n", s->ptt_mode,
           s->ptt_mode == PTT_MODE_AUTO ? "auto (tap=toggle, hold=momentary)" :
           (s->ptt_mode == PTT_MODE_TOGGLE ? "toggle (click to talk)" : "momentary (hold to talk)"));
    printf("protocol      0x%02x (%s)\n", radio_get_protocol(),
           radio_get_protocol() == RADIO_PROTO_LR ? "LR only" : "DEBUG - not LR only");
}

static int cmd_info(int argc, char **argv)
{
    (void)argc; (void)argv;
    uint8_t m[6];
    radio_get_mac(m);
    printf("MAC %02X:%02X:%02X:%02X:%02X:%02X\n", m[0], m[1], m[2], m[3], m[4], m[5]);
    print_settings(settings_get());
    return 0;
}

static int cmd_stats(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "reset") == 0) {
        radio_stats_reset();
        rx_stats_reset();
        printf("stats reset\n");
        return 0;
    }
    radio_stats_t r; rx_stats_t x;
    radio_get_stats(&r);
    rx_get_stats(&x);
    printf("radio tx ok %lu fail %lu timeout %lu err %lu\n", (unsigned long)r.tx_ok, (unsigned long)r.tx_fail,
           (unsigned long)r.tx_timeout, (unsigned long)r.tx_err);
    printf("radio rx total %lu bad_len %lu queue_drop %lu\n", (unsigned long)r.rx_total,
           (unsigned long)r.rx_bad_len, (unsigned long)r.rx_queue_drop);
    printf("rssi last %d avg %d min %d max %d, noise floor %d, last rate 0x%02x sig_mode %u\n",
           r.last_rssi, r.rssi_avg, r.rssi_min, r.rssi_max, r.noise_floor, r.last_rate, r.last_sig_mode);
    printf("rx ok %lu short %lu magic %lu version %lu len %lu type %lu payload %lu codec %lu own %lu other_group %lu\n",
           (unsigned long)x.ok, (unsigned long)x.bad_short, (unsigned long)x.bad_magic, (unsigned long)x.bad_version,
           (unsigned long)x.bad_len, (unsigned long)x.bad_type, (unsigned long)x.bad_payload,
           (unsigned long)x.bad_codec, (unsigned long)x.own, (unsigned long)x.other_group);
    printf("rx by type: voice %lu end %lu ping %lu pong %lu burst %lu\n", (unsigned long)x.voice,
           (unsigned long)x.voice_end, (unsigned long)x.ping, (unsigned long)x.pong, (unsigned long)x.burst);
    rangetest_print_status();
    return 0;
}

static int cmd_set(int argc, char **argv)
{
    if (argc != 3) {
        printf("usage: set <channel|group_base|tx_power_qdbm|phy_rate|volume|mic_gain_db> <value>\n");
        return 1;
    }
    settings_t s = *settings_get();
    long v = strtol(argv[2], NULL, 0);
    esp_err_t e = ESP_OK;
    if (!strcmp(argv[1], "channel")) {
        if (v < 1 || v > 8) { printf("channel 1..8\n"); return 1; }
        s.channel = (uint8_t)v;
        e = radio_set_channel(settings_wifi_channel(&s));
    } else if (!strcmp(argv[1], "group_base")) {
        if (v < 0 || v > 0xfff0) { printf("group_base 0..0xfff0\n"); return 1; }
        s.group_base = (uint16_t)v;
    } else if (!strcmp(argv[1], "tx_power_qdbm")) {
        if (v < 8 || v > 84) { printf("tx_power_qdbm 8..84 (0.25 dBm)\n"); return 1; }
        s.tx_power_qdbm = (uint8_t)v;
        e = radio_set_tx_power(s.tx_power_qdbm);
    } else if (!strcmp(argv[1], "phy_rate")) {
        if (v < 0 || v > 1) { printf("phy_rate 0 (LR 250k) | 1 (LR 500k)\n"); return 1; }
        s.phy_rate = (uint8_t)v;
        e = radio_set_rate(s.phy_rate);
    } else if (!strcmp(argv[1], "volume")) {
        if (v < 0 || v > 10) { printf("volume 0..10\n"); return 1; }
        s.volume = (uint8_t)v;
    } else if (!strcmp(argv[1], "mic_gain_db")) {
        if (v < 0 || v > 30) { printf("mic_gain_db 0..30\n"); return 1; }
        s.mic_gain_db = (uint8_t)v;
    } else if (!strcmp(argv[1], "ptt_mode")) {
        if (!strcmp(argv[2], "momentary") || !strcmp(argv[2], "0")) s.ptt_mode = PTT_MODE_MOMENTARY;
        else if (!strcmp(argv[2], "toggle") || !strcmp(argv[2], "1")) s.ptt_mode = PTT_MODE_TOGGLE;
        else if (!strcmp(argv[2], "auto") || !strcmp(argv[2], "2")) s.ptt_mode = PTT_MODE_AUTO;
        else { printf("ptt_mode momentary|toggle|auto\n"); return 1; }
    } else {
        printf("unknown key '%s'\n", argv[1]);
        return 1;
    }
    if (e != ESP_OK) { printf("error: %s\n", esp_err_to_name(e)); return 1; }
    settings_set(&s);
    print_settings(settings_get());
    printf("(live only - NVS save arrives in M5)\n");
    return 0;
}

static int cmd_get(int argc, char **argv)
{
    (void)argc; (void)argv;
    print_settings(settings_get());
    return 0;
}

static int cmd_rangetest(int argc, char **argv)
{
    if (argc < 2 || !strcmp(argv[1], "status")) { rangetest_print_status(); return 0; }
    if (!strcmp(argv[1], "on"))  { rangetest_set_active(true);  return 0; }
    if (!strcmp(argv[1], "off")) { rangetest_set_active(false); return 0; }
    printf("usage: rangetest on|off|status\n");
    return 1;
}

static int cmd_txcw(int argc, char **argv)
{
    long s = argc > 1 ? strtol(argv[1], NULL, 0) : 5;
    if (s < 1 || s > 60) { printf("txcw <1..60 s>\n"); return 1; }
    rangetest_txcw((uint32_t)s);
    return 0;
}

static int cmd_proto(int argc, char **argv)
{
    uint8_t b;
    if (argc != 2) { printf("usage: proto lr|bgn|bgnlr   (debug: LR proof, M1)\n"); return 1; }
    if (!strcmp(argv[1], "lr")) b = RADIO_PROTO_LR;
    else if (!strcmp(argv[1], "bgn")) b = RADIO_PROTO_BGN;
    else if (!strcmp(argv[1], "bgnlr")) b = RADIO_PROTO_BGN_LR;
    else { printf("lr|bgn|bgnlr\n"); return 1; }
    esp_err_t e = radio_set_protocol(b);
    printf("protocol 0x%02x: %s\n", b, esp_err_to_name(e));
    return e == ESP_OK ? 0 : 1;
}

static int cmd_reboot(int argc, char **argv)
{
    (void)argc; (void)argv;
    esp_restart();
    return 0;
}

static int cmd_headset(int argc, char **argv)
{
    (void)argc; (void)argv;
    audio_headset_print_info();
    return 0;
}

static int cmd_loopback(int argc, char **argv)
{
    if (argc != 2) {
        printf("loopback is %s\n", app_get_loopback() ? "ON" : "OFF");
        printf("usage: loopback on|off\n");
        return 0;
    }
    if (!strcmp(argv[1], "on")) {
        app_set_loopback(true);
        printf("loopback ON: mic -> DSP -> earphones\n");
    } else if (!strcmp(argv[1], "off")) {
        app_set_loopback(false);
        printf("loopback OFF\n");
    } else {
        printf("usage: loopback on|off\n");
        return 1;
    }
    return 0;
}

static int cmd_tone(int argc, char **argv)
{
    if (argc != 2) {
        printf("usage: tone <permit|roger|deny|vol|batt|tot|channel|<freq_hz>>\n");
        return 1;
    }
    app_play_tone(argv[1]);
    return 0;
}

static int cmd_talk(int argc, char **argv)
{
    const settings_t *s = settings_get();
    const char *mode_str = s->ptt_mode == PTT_MODE_AUTO ? "auto" :
                          (s->ptt_mode == PTT_MODE_TOGGLE ? "toggle" : "momentary");
    printf("PTT state: %s (mode: %s, state: %d) [gpio0=%d gpio4(talk)=%d gpio1(vol+)=%d gpio2(vol-)=%d]\n",
           app_get_ptt() ? "ON (Transmitting)" : "OFF", mode_str, (int)app_state(),
           gpio_get_level(0), gpio_get_level(4), gpio_get_level(1), gpio_get_level(2));

    if (argc < 2) {
        printf("usage: talk on|off|toggle|mode [momentary|toggle|auto]\n");
        return 0;
    }

    if (!strcmp(argv[1], "on")) {
        app_set_ptt_direct(true);
        printf("PTT forced ON: transmitting mic audio over Wi-Fi LR\n");
    } else if (!strcmp(argv[1], "off")) {
        app_set_ptt_direct(false);
        printf("PTT forced OFF: idle\n");
    } else if (!strcmp(argv[1], "toggle")) {
        app_set_ptt(true); // simulate press edge
        printf("PTT toggled\n");
    } else if (!strcmp(argv[1], "mode")) {
        if (argc < 3) {
            printf("current ptt mode: %s\n", mode_str);
            printf("usage: talk mode momentary|toggle|auto\n");
            return 0;
        }
        settings_t cur = *s;
        if (!strcmp(argv[2], "momentary")) cur.ptt_mode = PTT_MODE_MOMENTARY;
        else if (!strcmp(argv[2], "toggle")) cur.ptt_mode = PTT_MODE_TOGGLE;
        else if (!strcmp(argv[2], "auto")) cur.ptt_mode = PTT_MODE_AUTO;
        else { printf("unknown mode '%s' (momentary|toggle|auto)\n", argv[2]); return 1; }
        settings_set(&cur);
        printf("PTT mode set to: %s\n", argv[2]);
    } else {
        printf("usage: talk on|off|toggle|mode [momentary|toggle|auto]\n");
        return 1;
    }
    return 0;
}

// REPL on UART0 = the devkit's "UART" USB port (CH343 bridge).
esp_err_t console_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t rc = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    rc.prompt = "wt>";
    rc.max_cmdline_length = 128;
    esp_console_dev_uart_config_t hw = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_console_new_repl_uart(&hw, &rc, &repl), TAG, "repl");

    const esp_console_cmd_t cmds[] = {
        { .command = "info",      .help = "MAC and radio settings",                   .func = cmd_info },
        { .command = "stats",     .help = "stats [reset] - radio/rx/rangetest counters", .func = cmd_stats },
        { .command = "set",       .help = "set <key> <value> (channel|group_base|tx_power_qdbm|phy_rate|volume|mic_gain_db)", .func = cmd_set },
        { .command = "get",       .help = "show settings",                            .func = cmd_get },
        { .command = "headset",   .help = "show USB headset details and chosen rates",.func = cmd_headset },
        { .command = "talk",      .help = "talk on|off - Push-To-Talk voice transmit",.func = cmd_talk },
        { .command = "ptt",       .help = "ptt on|off - Push-To-Talk voice transmit", .func = cmd_talk },
        { .command = "loopback",  .help = "loopback on|off - mic to earphones locally",.func = cmd_loopback },
        { .command = "tone",      .help = "tone <permit|roger|deny|vol|batt|tot|channel|<freq>>", .func = cmd_tone },
        { .command = "rangetest", .help = "rangetest on|off|status",                  .func = cmd_rangetest },
        { .command = "txcw",      .help = "txcw <s> - back-to-back 176 B packets",    .func = cmd_txcw },
        { .command = "proto",     .help = "proto lr|bgn|bgnlr - debug Wi-Fi protocol bitmap", .func = cmd_proto },
        { .command = "reboot",    .help = "restart",                                  .func = cmd_reboot },
    };
    for (size_t i = 0; i < sizeof cmds / sizeof cmds[0]; i++) {
        ESP_RETURN_ON_ERROR(esp_console_cmd_register(&cmds[i]), TAG, "register %s", cmds[i].command);
    }
    ESP_RETURN_ON_ERROR(esp_console_register_help_command(), TAG, "help");
    return esp_console_start_repl(repl);
}
