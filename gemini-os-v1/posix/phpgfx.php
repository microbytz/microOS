<?php
echo "PHPGFX:start\n";
$win = gemini_win_create_content(190, 120, 96, 64, "PHP Gemini");
if ($win == 0) {
    echo "PHPGFX:create-fail\n";
    exit(1);
}
if (gemini_fill_rect($win, 0, 0, 96, 64, 0x382030) < 0 ||
    gemini_draw_string($win, 6, 8, "PHP GUI", 0xffffff) < 0) {
    echo "PHPGFX:draw-fail\n";
    exit(1);
}
echo "PHPGFX:window\n";

$pixels = array(0xcc8844, 0x4488cc, 0x4488cc, 0xcc8844);
if (gemini_blit($win, 8, 24, 2, 2, $pixels) < 0) {
    echo "PHPGFX:blit-fail\n";
    exit(1);
}
$readback = gemini_read_pixels($win, 8, 24, 2, 2);
if ($readback === false) {
    echo "PHPGFX:read-fail\n";
    exit(1);
}
for ($i = 0; $i < 4; $i++) {
    if (($readback[$i] & 0xffffff) != $pixels[$i]) {
        echo "PHPGFX:pixels-fail\n";
        exit(1);
    }
}
echo "PHPGFX:pixels\n";

gemini_set_title($win, "PHP Gemini 1.3");
gemini_beep(880);
gemini_sleep_ms(30);
gemini_beep(0);
echo "PHPGFX:done\n";
