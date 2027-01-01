<?php
require_once "/APPS/GEMCANVAS.PHP";
echo "PHPGFX:start\n";
$win = gemini_win_create_content(190, 120, 96, 64, "PHP Gemini");
if ($win == 0) {
    echo "PHPGFX:create-fail\n";
    exit(1);
}
$canvasPixels = array_fill(0, 32 * 16, 0);
$canvas = GeminiCanvas::fromPixels(32, 16, $canvasPixels);
if ($canvas === null) {
    echo "PHPGFX:canvas-init-fail\n";
    exit(1);
}
$canvas->clear(0x382030);
$canvas->fillRect(-2, -2, 4, 4, 0x55aaee);
$canvas->drawRect(0, 0, 32, 16, 0xffffff);
$canvas->fillRect(3, 3, 22, 8, 0x16846b);
$canvas->setPixel(2, 2, 0xf0c040);
if ($canvas->present($win) < 0 ||
    gemini_draw_string($win, 6, 8, "PHP GUI", 0xffffff) < 0) {
    echo "PHPGFX:draw-fail\n";
    exit(1);
}
echo "PHPGFX:window\n";
$canvasReadback = gemini_read_pixels($win, 0, 0, 3, 3);
if ($canvasReadback === false || $canvasReadback[0] != 0xffffff ||
    $canvasReadback[4] != 0x55aaee || $canvasReadback[8] != 0xf0c040) {
    echo "PHPGFX:canvas-fail\n";
    exit(1);
}
echo "PHPGFX:canvas\n";

$canvas->drawLine(5, 12, 10, 15, 0x0000ff);
$canvas->fillCircle(8, 12, 1, 0xff0000);
$polygon = [[12, 10], [16, 10], [14, 14]];
$intersections = array_fill(0, count($polygon), 0);
if ($canvas->fillPolygon($polygon, $intersections, 0x00ffff) < 0) {
    echo "PHPGFX:polygon-fail\n";
    exit(1);
}
$canvas->drawPolygon([[23, 2], [27, 2], [27, 6], [23, 6]], 0xff00ff);
$canvas->drawEllipse(30, 5, 2, 1, 0xff00ff);
$canvas->setPixel(20, 12, 0x0000ff);
$canvas->blendPixel(20, 12, 0x80ff0000);
$canvas->setPixel(21, 12, 0x0000ff);
if ($canvas->blitRect(21, 12, [0x80ff0000], 1, 1, 1, 0, 0, 1, 1, true) < 0) {
    echo "PHPGFX:blend-blit-fail\n";
    exit(1);
}
$paddedSprite = [0xabcdef, 0x223344, 0xdeadbeef, 0x556677, 0x8899aa, 0xdeadbeef];
if ($canvas->blitRect(17, 10, $paddedSprite, 2, 2, 3, 0, 0, 2, 2) < 0) {
    echo "PHPGFX:blit-rect-fail\n";
    exit(1);
}
$sprite = [0x11aa22, 0x223344, 0x445566, 0x667788];
if ($canvas->blitScaled(22, 10, 4, 4, $sprite, 2, 2, 2) < 0) {
    echo "PHPGFX:sprite-fail\n";
    exit(1);
}
$canvas->setPixel(27, 11, 0x0000ff);
if ($canvas->blitScaled(27, 10, 2, 2, [0x80ff0000], 1, 1, 1, true) < 0 ||
    $canvas->drawTextDefault(0, 8, "A", 0xffffffff) < 0 ||
    $canvas->drawTextDefault(8, 8, "\xC3\xA9", 0xffff00ff) < 0) {
    echo "PHPGFX:blend-text-fail\n";
    exit(1);
}
$customFont = [
    'firstChar' => 90, 'glyphCount' => 1, 'glyphWidth' => 1, 'glyphHeight' => 1,
    'advanceX' => 1, 'lineHeight' => 1, 'rowStrideBytes' => 1,
    'glyphStrideBytes' => 1, 'data' => [255], 'format' => 0,
];
if ($canvas->drawText($customFont, 31, 14, "Z", 0xffffffff) < 0) {
    echo "PHPGFX:custom-text-fail\n";
    exit(1);
}
$canvas->drawCircle(30, 11, 1, 0xffaa00);
$canvas->setPixel(29, 12, 0x0000ff);
$canvas->blendRect(29, 12, 1, 1, 0x8000ff00);
$atomicScratch = array_fill(0, 32 * 16, 0);
if ($canvas->presentAtomic($win, 0, 0, $atomicScratch) < 0) {
    echo "PHPGFX:atomic-present-fail\n";
    exit(1);
}
$advanced = gemini_read_pixels($win, 0, 0, 32, 16);
if ($advanced === false || $advanced[12 * 32 + 8] != 0xff0000 ||
    $advanced[11 * 32 + 15] != 0x00ffff ||
    $advanced[12 * 32 + 20] != 0x80007f ||
    $advanced[12 * 32 + 21] != 0x80007f ||
    $advanced[11 * 32 + 18] != 0x8899aa ||
    $advanced[5 * 32 + 28] != 0xff00ff ||
    $advanced[2 * 32 + 23] != 0xff00ff ||
    $advanced[11 * 32 + 29] != 0xffaa00 ||
    $advanced[12 * 32 + 29] != 0x00807f ||
    $advanced[14 * 32 + 31] != 0xffffff ||
    $advanced[11 * 32 + 23] != 0x11aa22 ||
    $advanced[11 * 32 + 27] != 0x80007f ||
    $advanced[8 * 32 + 3] != 0xffffff ||
    $advanced[8 * 32 + 12] != 0xff00ff ||
    $advanced[14 * 32 + 8] != 0x0000ff) {
    echo "PHPGFX:advanced-fail\n";
    exit(1);
}
$partialScratch = array_fill(0, 27 * 6, 0);
if ($canvas->presentRectAtomic($win, 0, 40, 5, 10, 27, 6, $partialScratch) < 0 ||
    $canvas->presentRect($win, 0, 30, 22, 10, 4, 4) < 0) {
    echo "PHPGFX:partial-present-fail\n";
    exit(1);
}
$partial = gemini_read_pixels($win, 3, 42, 1, 1);
if ($partial === false || $partial[0] != 0xff0000) {
    echo "PHPGFX:partial-readback-fail\n";
    exit(1);
}
echo "PHPGFX:advanced\n";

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

// Scalable TrueType text: load the test font, checked-init native side,
// measure, draw onto a private canvas and count ink.
$fontBytes = file_get_contents("/APPS/VERDANA.TTF");
if ($fontBytes === false || strlen($fontBytes) < 1000) {
    echo "PHPGFX:ttf-load-fail\n";
    exit(1);
}
$ttfHandle = gemini_ttf_init($fontBytes);
if ($ttfHandle === false || $ttfHandle < 1) {
    echo "PHPGFX:ttf-init-fail\n";
    exit(1);
}
$lineHeight = gemini_ttf_line_height($ttfHandle, 12.0);
$measured = gemini_ttf_measure($ttfHandle, 12.0, "Ttf7");
if ($lineHeight === false || $measured === false || !$lineHeight || !$measured) {
    echo "PHPGFX:ttf-measure-fail\n";
    exit(1);
}
$ttfPixels = array_fill(0, 64 * 20, 0);
$ttfCanvas = GeminiCanvas::fromPixels(64, 20, $ttfPixels);
if (!$ttfCanvas || !$ttfCanvas->drawTtfText($ttfHandle, 1, 1, 12.0, "Ttf7", -1)) {
    echo "PHPGFX:ttf-draw-fail\n";
    exit(1);
}
if ($ttfCanvas->present($win, 16, 42) < 0) {
    echo "PHPGFX:ttf-present-fail\n";
    exit(1);
}
$ink = 0;
foreach ($ttfCanvas->pixels() as $p) {
    if ($p != 0) $ink++;
}
gemini_ttf_free($ttfHandle);
if ($ink < 10) {
    echo "PHPGFX:ttf-ink-fail\n";
    exit(1);
}
echo "PHPGFX:ttf\n";

gemini_set_title($win, "PHP Gemini 1.3");
gemini_beep(880);
gemini_sleep_ms(30);
gemini_beep(0);
echo "PHPGFX:done\n";
