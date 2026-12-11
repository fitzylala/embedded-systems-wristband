#include "protocol.h"

void proto_header_init(proto_header_t *hdr, proto_type_t type, uint16_t seq)
{
    hdr->magic = PROTO_MAGIC;
    hdr->type = (uint8_t)type;
    hdr->conductor_id = PROTO_CONDUCTOR_ID;
    hdr->seq = seq;
}

static size_t expected_size(uint8_t type)
{
    switch (type)
    {
    case PKT_BEACON:
        return sizeof(proto_beacon_t);
    case PKT_CUE:
        return sizeof(proto_cue_t);
    case PKT_STATUS:
        return sizeof(proto_status_t);
    default:
        return 0; /* unknown type */
    }
}

bool proto_validate(const uint8_t *data, size_t len, proto_type_t *type_out)
{
    if (data == NULL || len < sizeof(proto_header_t))
    {
        return false;
    }

    const proto_header_t *hdr = (const proto_header_t *)data;
    if (hdr->magic != PROTO_MAGIC || hdr->conductor_id != PROTO_CONDUCTOR_ID)
    {
        return false;
    }

    size_t want = expected_size(hdr->type);
    if (want == 0 || len != want)
    {
        return false;
    }

    if (type_out != NULL)
    {
        *type_out = (proto_type_t)hdr->type;
    }
    return true;
}
