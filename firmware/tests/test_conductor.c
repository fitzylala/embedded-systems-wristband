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

int main(void)
{
    test_show_state();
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
    proto_status_t status = {.device_id = 0xa3f2, .rssi_f = -58, .state = PRESENCE_IN,
                             .offset_us = -140, .missed_frames = 2};
    proto_header_init(&status.hdr, PKT_STATUS, 1);
    char output[128];
    assert(host_format_band(output, sizeof(output), &status));
    assert(strcmp(output, "{\"type\":\"band\",\"dev\":\"A3F2\",\"rssi\":-58,\"state\":\"IN\",\"offset_us\":-140,\"missed\":2}") == 0);
    assert(!host_format_band(output, 4, &status));
    status.state = 9;
    assert(!host_format_band(output, sizeof(output), &status));
    puts("conductor tests passed");
    return 0;
}
