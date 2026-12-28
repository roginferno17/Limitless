package dev.limitless.app.core

/** Wire protocol v1 constants. Mirror of protocol/protocol.md. */
object Proto {
    const val MAGIC_HOST = 0x4C544D4C      // "LMTL"
    const val MAGIC_DEV = 0x414B544C       // "LTKA"
    const val MAGIC_VFRAME = 0x564D544C    // "LTMV" (LE bytes L T M V -> 0x564D544C)
    const val VERSION = 1

    const val CH_VIDEO = 1
    const val CH_CONTROL = 2
    const val CH_TELEMETRY = 3
    const val CH_AUDIO = 4
    const val AUDIO_MAGIC = 0x4C445541 // "AUDL"
    const val CH_CAMERA = 5
    const val CAMERA_MAGIC = 0x43414D47 // "CAMG" (JPEG camera channel config magic)

    const val HANDSHAKE_SIZE = 28
    const val HANDSHAKE_ACK_SIZE = 12
    const val VFRAME_HEADER_SIZE = 52

    const val FLAG_KEY = 1
    const val FLAG_CONFIG = 2
    const val FLAG_HDR10 = 4

    // control message types (host -> device)
    const val T_PING = 1
    const val T_SET_MODE = 2
    const val T_CURSOR = 3
    const val T_TOUCH = 4
    const val T_ISLAND_CONFIG = 6
    const val T_DECK_RESULT = 8
    const val T_HOTKEY = 9
    const val T_DISPLAY_INFO = 10
    const val T_REQUEST_STATS = 11
    const val T_AUDIO_STATE = 12 // host -> device: u8 active (PC audio routed to tablet speakers)
    const val T_CAMERA_STATE = 13 // host -> device: u8 active (tablet camera override active on PC)
    const val T_CAMERA_REQ = 14 // host -> device: ask tablet to request CAMERA permission if needed
    const val T_ISLAND_DISMISS = 16 // host -> device: right-click inside Island; collapse and latch hover until cursor exits
    const val T_AUDIO_LEVEL = 17 // host -> device: u8 master (0-100); u8 muted; u8 reserved[2]
    const val T_IMMERSIVE_STATE = 18 // host -> device: u8 active; u8 reserved[3]
    const val T_ISLAND_SCROLL = 19 // host -> device: i16 wheel steps over Island panel
    const val T_AUDIO_FX_STATE = 20 // host -> device: u8 enabled; u8 profile; u8 values[5] (0..100); u8 reserved
    const val T_PILL_IMAGE = 22 // host -> device: u8 pillIndex (0=upper, 1=lower); u8 reserved[3]; u8 pngBytes[]
    const val T_ISLAND_GRADIENT = 23 // host -> device: u8 active; u8 reserved[3]; u32 c0..c3 (ARGB)
    const val T_ISLAND_OVERLAY = 24 // host -> device: f32 x,y,w,h (normalized to panel); u8 pngBytes[]
    const val T_SPOTIFY_MEDIA = 25 // host -> device: u8 active; u8 hasArt; u16 tLen; u16 aLen; u8 playbackState; u8 posTenths; u32 posSec; u32 durSec; utf8 title, artist; artBytes
    const val T_SPOTIFY_SPECTRUM = 26 // host -> device: u8 bass (0..255); u8 bands[24] (0..255)
    const val T_STREAM_MODE = 28 // host -> device: u8 lightChosen; u8 lightRunning; u8; u8 acknowledged; u16 w,h,fps,targetMbps; u32 measuredMbps*100
    const val T_SCREEN_OFF_WAKE = 27 // host -> device: wake tablet screen from Moon mode

    // control message types (device -> host)
    const val T_PONG = 101
    const val T_HELLO = 102
    const val T_VSTATS = 103
    const val T_REQUEST_IDR = 104
    const val T_ISLAND_STATE = 105
    const val T_DECK_EXEC = 106
    const val T_MODE_CHANGED = 107
    const val T_ORIENTATION = 109
    const val T_SCREEN_OFF_STATE = 110 // device -> host: u8 off; u8 reserved[3]
    const val T_TOUCH_FRAME = 120 // device -> host: atomic multi-pointer touch frame (12 bytes/pointer)

    // telemetry envelope types
    const val T_PC_TELEMETRY = 1

    const val MODE_SECONDARY = 0
    const val MODE_DECK = 2
}
