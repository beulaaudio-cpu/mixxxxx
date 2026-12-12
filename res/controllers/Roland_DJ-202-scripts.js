// ============================================================================
// DJSharky - AI Automated DJ Software (fork of Mixxx, GPL-2.0-or-later)
// Developer: Sanjay C
// AI-assisted code (Claude).
//
// Roland DJ-202 mapping (2 decks).
// Based on Mixxx (https://github.com/mixxxdj/mixxx). Licensed GPL v2 or later.
//
// MIDI codes for transport, mixer, EQ, tempo, load, crossfader, hotcue and loop
// pads were taken from the publicly documented behaviour of the DJ-202 (status
// 0x90/0x91 = deck 1/2, +2 when SHIFT is held, 0xBF = global section).
// The jog wheel (touch note 0x06, turn CC 0x06), the SYNC note (0x02), and the
// browse encoder (0xBF 0x00/0x01) were NOT confirmed against hardware.
// If one does not react, start Mixxx with `--controllerDebug`, move the control
// and read the real status/data bytes from mixxx.log, then fix the number in
// Roland_DJ-202.midi.xml.
// ============================================================================

var DJ202 = {};

// Tweakables
DJ202.stripSearchScaling = 50;   // how far SHIFT+jog seeks
DJ202.scratch = {intervalsPerRev: 512, rpm: 33 + 1 / 3, alpha: 1 / 8, beta: 1 / 256};

DJ202.LED_ON = 0x7F;
DJ202.LED_OFF = 0x00;

DJ202.groups = ["[Channel1]", "[Channel2]"];
DJ202.shifted = false;   // global shift state, set when a 0x92/0x93 message arrives
DJ202.lsb = {};          // last received 14 bit LSB values
DJ202.connections = [];

// ---------------------------------------------------------------- helpers
DJ202.deckOf = function(status) {
    return status & 0x01;
};

DJ202.isShift = function(status) {
    return (status & 0x02) !== 0;
};

DJ202.led = function(status, note, on) {
    midi.sendShortMsg(status, note, on ? DJ202.LED_ON : DJ202.LED_OFF);
};

DJ202.bindLed = function(group, key, status, note, onValue) {
    var conn = engine.makeConnection(group, key, function(value) {
        DJ202.led(status, note, onValue === undefined ? value > 0 : value === onValue);
    });
    DJ202.connections.push(conn);
    conn.trigger();
};

DJ202.combine14 = function(name, msb) {
    return (msb << 7) | (DJ202.lsb[name] || 0);
};

// ----------------------------------------------------------- init/shutdown
DJ202.init = function() {
    // Ask the controller for its current state and unlock all pad layers.
    midi.sendSysexMsg([0xF0, 0x00, 0x20, 0x7F, 0x00, 0xF7], 6);
    midi.sendSysexMsg([0xF0, 0x00, 0x20, 0x7F, 0x01, 0xF7], 6);

    for (var d = 0; d < 2; d++) {
        var g = DJ202.groups[d];
        var s = 0x90 + d;
        DJ202.bindLed(g, "play_indicator", s, 0x00);
        DJ202.bindLed(g, "cue_indicator", s, 0x01);
        DJ202.bindLed(g, "keylock", s, 0x0D);
        DJ202.bindLed(g, "pfl", s, 0x1B);
        // SYNC LED uses two notes: 0x02 = on, 0x03 = off.
        (function(deck, group) {
            var conn = engine.makeConnection(group, "sync_enabled", function(value) {
                midi.sendShortMsg(0x90 + deck, value ? 0x02 : 0x03, DJ202.LED_ON);
            });
            DJ202.connections.push(conn);
            conn.trigger();
        })(d, g);
        // Hotcue pad LEDs
        for (var n = 1; n <= 8; n++) {
            DJ202.bindLed(g, "hotcue_" + n + "_status", 0x94 + d, n);
        }
    }
};

DJ202.shutdown = function() {
    DJ202.connections.forEach(function(conn) { conn.disconnect(); });
    DJ202.connections = [];
    for (var d = 0; d < 2; d++) {
        var s = 0x90 + d;
        [0x00, 0x01, 0x0D, 0x1B].forEach(function(note) { DJ202.led(s, note, false); });
        midi.sendShortMsg(s, 0x02, DJ202.LED_OFF);
        midi.sendShortMsg(s, 0x03, DJ202.LED_OFF);
        for (var n = 1; n <= 8; n++) { DJ202.led(0x94 + d, n, false); }
    }
};

// -------------------------------------------------------------- transport
DJ202.play = function(channel, control, value, status) {
    if (value === 0) { return; }
    var g = DJ202.groups[DJ202.deckOf(status)];
    if (DJ202.isShift(status)) {
        engine.setValue(g, "reverse", engine.getValue(g, "reverse") ? 0 : 1);
    } else {
        engine.setValue(g, "play", engine.getValue(g, "play") ? 0 : 1);
    }
};

DJ202.cue = function(channel, control, value, status) {
    var g = DJ202.groups[DJ202.deckOf(status)];
    if (DJ202.isShift(status)) {
        engine.setValue(g, "start", value > 0 ? 1 : 0);   // SHIFT+CUE: go to start
    } else {
        engine.setValue(g, "cue_default", value > 0 ? 1 : 0);
    }
};

DJ202.sync = function(channel, control, value, status) {
    if (value === 0) { return; }
    var g = DJ202.groups[DJ202.deckOf(status)];
    if (DJ202.isShift(status)) {
        engine.setValue(g, "quantize", engine.getValue(g, "quantize") ? 0 : 1);
    } else {
        engine.setValue(g, "sync_enabled", engine.getValue(g, "sync_enabled") ? 0 : 1);
    }
};

DJ202.keylock = function(channel, control, value, status) {
    if (value === 0) { return; }
    var g = DJ202.groups[DJ202.deckOf(status)];
    engine.setValue(g, "keylock", engine.getValue(g, "keylock") ? 0 : 1);
};

DJ202.pfl = function(channel, control, value, status) {
    if (value === 0) { return; }
    var g = DJ202.groups[DJ202.deckOf(status)];
    engine.setValue(g, "pfl", engine.getValue(g, "pfl") ? 0 : 1);
};

DJ202.loadTrack = function(channel, control, value, status) {
    if (value === 0) { return; }
    var g = DJ202.groups[control & 0x01];   // 0x02 -> deck 1, 0x03 -> deck 2
    engine.setValue(g, "LoadSelectedTrack", 1);
};

// ---------------------------------------------------------- mixer / knobs
DJ202.gain = function(channel, control, value, status) {
    var g = DJ202.groups[DJ202.deckOf(status)];
    engine.setValue(g, "pregain", script.absoluteNonLin(value, 0, 1, 4));
};

DJ202.volume = function(channel, control, value, status) {
    var g = DJ202.groups[DJ202.deckOf(status)];
    engine.setValue(g, "volume", script.absoluteLin(value, 0, 1));
};

DJ202.filter = function(channel, control, value, status) {
    var d = DJ202.deckOf(status) + 1;
    engine.setValue("[QuickEffectRack1_[Channel" + d + "]]", "super1", script.absoluteLin(value, 0, 1));
};

// control: 0x1F = low, 0x1E = mid, 0x1D = high
DJ202.eq = function(channel, control, value, status) {
    var d = DJ202.deckOf(status) + 1;
    var param = {0x1F: 1, 0x1E: 2, 0x1D: 3}[control];
    if (param === undefined) { return; }
    engine.setValue("[EqualizerRack1_[Channel" + d + "]_Effect1]", "parameter" + param,
        script.absoluteLin(value, 0, 1));
};

// 14 bit controls: MSB arrives on CC n, LSB on CC n + 0x20.
DJ202.crossfaderMsb = function(channel, control, value) {
    engine.setValue("[Master]", "crossfader", script.absoluteLin(DJ202.combine14("xf", value), -1, 1, 0, 0x3FFF));
};
DJ202.crossfaderLsb = function(channel, control, value) {
    DJ202.lsb.xf = value;
};

DJ202.tempoMsb = function(channel, control, value, status) {
    var d = DJ202.deckOf(status);
    var raw = DJ202.combine14("tempo" + d, value);
    // If the fader feels inverted (up = faster), swap -1 and 1 below.
    engine.setValue(DJ202.groups[d], "rate", script.absoluteLin(raw, -1, 1, 0, 0x3FFF));
};
DJ202.tempoLsb = function(channel, control, value, status) {
    DJ202.lsb["tempo" + DJ202.deckOf(status)] = value;
};

// ---------------------------------------------------------------- jog wheel
DJ202.wheelTouch = function(channel, control, value, status) {
    var d = DJ202.deckOf(status);
    if (value > 0 && !DJ202.isShift(status)) {
        var s = DJ202.scratch;
        engine.scratchEnable(d + 1, s.intervalsPerRev, s.rpm, s.alpha, s.beta);
    } else {
        engine.scratchDisable(d + 1);
    }
};

DJ202.wheelTurn = function(channel, control, value, status) {
    var d = DJ202.deckOf(status);
    var g = DJ202.groups[d];
    var delta = value - 64;
    if (engine.isScratching(d + 1)) {
        engine.scratchTick(d + 1, delta);
    } else if (DJ202.isShift(status)) {
        // SHIFT+jog: fast seek, scaled by song length so one turn covers a
        // consistent amount of time.
        var duration = engine.getValue(g, "duration");
        if (duration > 0) {
            var pos = engine.getValue(g, "playposition");
            var next = pos + (delta / 255 / duration) * DJ202.stripSearchScaling;
            engine.setValue(g, "playposition", Math.min(1, Math.max(0, next)));
        }
    } else {
        engine.setValue(g, "jog", delta);   // pitch bend
    }
};

// ------------------------------------------------------------------ library
DJ202.browse = function(channel, control, value) {
    // control 0x00 = plain turn, 0x01 = SHIFT turn (page scroll)
    var up = value > 0x40;   // relative encoder: 127 = up, 1 = down
    var shifted = (control & 0x01) === 1;
    var key = up ? (shifted ? "ScrollUp" : "MoveUp") : (shifted ? "ScrollDown" : "MoveDown");
    engine.setValue("[Library]", key, 1);
};

// -------------------------------------------------------------- pads (0x94/0x95)
DJ202.pad = function(channel, control, value, status) {
    var d = status & 0x01;           // 0x94 -> deck 1, 0x95 -> deck 2
    var g = DJ202.groups[d];
    if (control >= 0x01 && control <= 0x08) {
        engine.setValue(g, "hotcue_" + control + "_activate", value > 0 ? 1 : 0);
    } else if (control >= 0x09 && control <= 0x10) {
        // SHIFT+pad: delete the hotcue
        if (value > 0) { engine.setValue(g, "hotcue_" + (control - 8) + "_clear", 1); }
    } else if (control >= 0x11 && control <= 0x14) {
        var size = [1, 2, 4, 8][control - 0x11];
        engine.setValue(g, "beatloop_" + size + "_toggle", value > 0 ? 1 : 0);
    } else if (control === 0x15) {
        engine.setValue(g, "loop_in", value > 0 ? 1 : 0);
    } else if (control === 0x16) {
        engine.setValue(g, "loop_out", value > 0 ? 1 : 0);
    } else if (control === 0x17 || control === 0x18) {
        if (value > 0) { engine.setValue(g, "reloop_toggle", 1); }
    }
};
