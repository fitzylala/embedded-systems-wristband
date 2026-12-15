#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "conductor_logic.h"

static void test_show_state(void)
{
    show_state_t state;
    show_state_init(&state);
    assert(!state.host && state.running && state.fallback);
    assert(show_state_heartbeat(&state, 100));
    assert(state.host && !state.running && !state.fallback);
    show_state_set_running(&state, true);
    assert(!show_state_heartbeat(&state, 500));
    assert(state.running);
    assert(!show_state_check_timeout(&state, 3000499));
    assert(show_state_check_timeout(&state, 3000500));
    assert(!state.host && state.running && state.fallback);
    assert(show_state_heartbeat(&state, 4000000));
    assert(state.host && !state.running);
    show_state_set_running(&state, true);
    show_state_set_running(&state, false);
    assert(!state.running && !state.fallback);
}

static void test_band_list(void)
{
    band_list_t list = {0};
    const uint8_t id_a[DEVICE_ID_SIZE] = {0xa4, 0xcf, 0x12, 0x00, 0xa3, 0xf2};
    const uint8_t id_b[DEVICE_ID_SIZE] = {0xa4, 0xcf, 0x12, 0x00, 0xb0, 0x01};
    status_report_t a = {.device_id = {0xa4, 0xcf, 0x12, 0x00, 0xa3, 0xf2}, .status.state = PRESENCE_OUT};
    status_report_t b = {.device_id = {0xa4, 0xcf, 0x12, 0x00, 0xb0, 0x01}, .status.state = PRESENCE_IN};
    uint8_t id[DEVICE_ID_SIZE] = {0};
    assert(device_short_id(id_a) == 0xa3f2 && device_short_id(id_b) == 0xb001);
    assert(!band_list_remove_quiet(&list, BAND_QUIET_US, id));
    assert(band_list_update(&list, &a, 1000));
    assert(band_list_update(&list, &b, 2000));
    assert(!band_list_update(&list, &a, 3000));
    a.status.state = PRESENCE_IN;
    assert(band_list_update(&list, &a, 4000) && list.count == 2);
    assert(!band_list_remove_quiet(&list, 1999 + BAND_QUIET_US, id));
    assert(band_list_remove_quiet(&list, 2000 + BAND_QUIET_US, id) && memcmp(id, id_b, sizeof(id)) == 0);
    assert(!band_list_remove_quiet(&list, 2000 + BAND_QUIET_US, id) && list.count == 1);
    assert(band_list_remove_quiet(&list, 4000 + BAND_QUIET_US, id) && memcmp(id, id_a, sizeof(id)) == 0);
    assert(list.count == 0);
    for (unsigned i = 0; i < MAX_BANDS; i++) {
        a.device_id[DEVICE_ID_SIZE - 1] = (uint8_t)i;
        assert(band_list_update(&list, &a, 0));
    }
    a.device_id[DEVICE_ID_SIZE - 1] = MAX_BANDS;
    assert(!band_list_update(&list, &a, 0) && list.count == MAX_BANDS);
}

static void test_event_line(void)
{
    event_line_t line = {0};
    event_line_add(&line, "Cue #%u %s", 9999u, lcd_pattern_name(PATTERN_RIPPLE));
    assert(strcmp(event_line_text(&line, 0), "Cue #9999 RIPPLE") == 0);
    event_line_add(&line, "Band %04X %s", 0xA3F2u, lcd_presence_name(PRESENCE_LEAVING));
    assert(strcmp(event_line_text(&line, 0), "Band A3F2 LEAVE") == 0);

    /* A warning hides newer events for 3 s, but not a newer warning. */
    event_line_warn(&line, 1000, "! Cue failed");
    event_line_add(&line, "Show started");
    assert(strcmp(event_line_text(&line, 999 + WARNING_HOLD_US), "! Cue failed") == 0);
    assert(strcmp(event_line_text(&line, 1000 + WARNING_HOLD_US), "Show started") == 0);
    event_line_warn(&line, 1000, "! Cue failed");
    event_line_warn(&line, 2000, "! #%u refused", 7u);
    assert(strcmp(event_line_text(&line, 2000), "! #7 refused") == 0);
    /* With no newer event, the warning stays. */
    assert(strcmp(event_line_text(&line, 100 * WARNING_HOLD_US), "! #7 refused") == 0);

    /* Text that is too long is cut to the LCD's width. */
    event_line_add(&line, "%s", "12345678901234567890");
    assert(strcmp(event_line_text(&line, 100 * WARNING_HOLD_US), "1234567890123456") == 0);
}

static void test_lcd_status(void)
{
    char text[LCD_TEXT_SIZE];
    lcd_format_status(text, true, true, 2);
    assert(strcmp(text, "RUN Host:OK B:2") == 0);
    lcd_format_status(text, false, false, MAX_BANDS);
    assert(strcmp(text, "OFF Host:-- B:32") == 0);
}

int main(void)
{
    test_show_state();
    test_band_list();
    test_event_line();
    test_lcd_status();
    host_command_t command;
    const char *valid = "{\"id\":7,\"cmd\":\"cue\",\"pattern\":\"ripple\","
                        "\"rgb\":[0,128,255],\"sections\":[0,31],\"delay_ms\":200}";
    assert(host_command_parse(valid, &command) == NULL);
    assert(command.has_id && command.id == 7 && command.type == COMMAND_CUE);
    assert(command.cue.pattern == PATTERN_RIPPLE && command.cue.g == 128);
    assert(command.cue.section_mask == (UINT32_C(1) | (UINT32_C(1) << 31)));
    assert(command.delay_ms == 200 && command.cue.duration_ms == 1000 && command.cue.ripple_step_ms == 150);
    assert(host_prepare_cue(&command.cue, 9, 200, 123456, 1));
    assert(command.cue.cue_id == 9 && command.cue.target_time_us == 323456);
    assert(!host_prepare_cue(&command.cue, 9, 200, 123456, 2));
    assert(!host_prepare_cue(&command.cue, 9, 10000, 0, 8));
    assert(!host_prepare_cue(&command.cue, 9, 200, INT64_MAX, 0));
    assert(host_command_parse("{\"id\":2,\"cmd\":\"cue\",\"pattern\":\"flash\"}", &command));
    assert(command.has_id && command.id == 2);
    assert(host_command_parse("{\"id\":3,\"cmd\":\"cue\",\"pattern\":\"off\",\"rgb\":[0,0,0],\"sections\":[32],\"delay_ms\":200}", &command));
    assert(host_command_parse("{\"id\":3,\"cmd\":\"cue\",\"pattern\":\"off\",\"rgb\":[0,0,0],\"sections\":[0],\"delay_ms\":199}", &command));
    assert(host_command_parse("{\"id\":3,\"cmd\":\"set\",\"param\":\"tx_power\",\"value\":8.5}", &command));
    assert(host_command_parse("{\"id\":3,\"cmd\":\"set\",\"param\":\"tx_power\",\"value\":21}", &command));
    assert(host_command_parse("{\"id\":3,\"cmd\":\"unknown\"}", &command) && command.has_id);
    assert(host_command_parse("{broken", &command));
    assert(host_command_parse("{\"cmd\":\"start\"}", &command));
    assert(host_command_parse("{\"cmd\":\"heartbeat\"}", &command) == NULL && command.type == COMMAND_HEARTBEAT);
    assert(host_command_parse("{\"id\":1,\"cmd\":\"set\",\"param\":\"tx_power\",\"value\":20}", &command) == NULL && command.tx_power == 20);
    status_report_t report = {.device_id = {0xa4, 0xcf, 0x12, 0x00, 0xa3, 0xf2},
                              .status = {.rssi_f = -58, .state = PRESENCE_IN,
                                         .offset_us = -140, .missed_frames = 2}};
    proto_header_init(&report.status.hdr, PKT_STATUS, 1);
    char output[128];
    assert(host_format_band(output, sizeof(output), &report));
    assert(strcmp(output, "{\"type\":\"band\",\"dev\":\"A4CF1200A3F2\",\"rssi\":-58,\"state\":\"IN\",\"offset_us\":-140,\"missed\":2}") == 0);
    assert(!host_format_band(output, 4, &report));
    report.status.state = 9;
    assert(!host_format_band(output, sizeof(output), &report));
    puts("conductor tests passed");
    return 0;
}
