<?php
final class GeminiCanvas
{
    private const MAX_BLIT_PIXELS = 4194304;

    private int $width;
    private int $height;
    private array $pixels;

    private function __construct(int $width, int $height, array $pixels)
    {
        $this->width = $width;
        $this->height = $height;
        $this->pixels = $pixels;
    }

    public function width(): int
    {
        return $this->width;
    }

    public function height(): int
    {
        return $this->height;
    }

    public function pixels(): array
    {
        return $this->pixels;
    }

    public static function fromPixels(int $width, int $height, array $pixels): ?self
    {
        if ($width < 1 || $height < 1 || $width > 65535 || $height > 65535 ||
            $width > intdiv(self::MAX_BLIT_PIXELS, $height) || count($pixels) < $width * $height) {
            return null;
        }
        return new self($width, $height, $pixels);
    }

    public function clear(int $color): void
    {
        $color &= 0xffffff;
        for ($i = 0, $n = $this->width * $this->height; $i < $n; $i++) {
            $this->pixels[$i] = $color;
        }
    }

    public function setPixel(int $x, int $y, int $color): void
    {
        if ($x < 0 || $y < 0 || $x >= $this->width || $y >= $this->height) {
            return;
        }
        $this->pixels[$y * $this->width + $x] = $color & 0xffffff;
    }

    public function fillRect(int $x, int $y, int $width, int $height, int $color): void
    {
        if ($width <= 0 || $height <= 0) {
            return;
        }
        if ($x < 0) {
            $width += $x;
            $x = 0;
        }
        if ($y < 0) {
            $height += $y;
            $y = 0;
        }
        if ($x >= $this->width || $y >= $this->height || $width <= 0 || $height <= 0) {
            return;
        }
        $width = min($width, $this->width - $x);
        $height = min($height, $this->height - $y);
        $color &= 0xffffff;
        for ($row = $y; $row < $y + $height; $row++) {
            $start = $row * $this->width + $x;
            for ($col = 0; $col < $width; $col++) {
                $this->pixels[$start + $col] = $color;
            }
        }
    }

    public function drawRect(int $x, int $y, int $width, int $height, int $color): void
    {
        if ($width <= 0 || $height <= 0) {
            return;
        }
        $this->fillRect($x, $y, $width, 1, $color);
        if ($height > 1 && $y <= PHP_INT_MAX - ($height - 1)) {
            $this->fillRect($x, $y + $height - 1, $width, 1, $color);
        }
        if ($height > 2) {
            $innerY = $y < PHP_INT_MAX ? $y + 1 : PHP_INT_MAX;
            $this->fillRect($x, $innerY, 1, $height - 2, $color);
            if ($x <= PHP_INT_MAX - ($width - 1)) {
                $this->fillRect($x + $width - 1, $innerY, 1, $height - 2, $color);
            }
        }
    }

    private static function argbChannel(int|float $argb, int $shift): int
    {
        $value = (float)$argb;
        if ($value < 0) {
            $value += 4294967296.0;
        }
        return (int)fmod(floor($value / (2 ** $shift)), 256.0);
    }

    public function blendPixel(int $x, int $y, int|float $argb): void
    {
        if ($x < 0 || $y < 0 || $x >= $this->width || $y >= $this->height) {
            return;
        }
        $alpha = self::argbChannel($argb, 24);
        if ($alpha === 0) {
            return;
        }
        $index = $y * $this->width + $x;
        $srcRed = self::argbChannel($argb, 16);
        $srcGreen = self::argbChannel($argb, 8);
        $srcBlue = self::argbChannel($argb, 0);
        if ($alpha === 255) {
            $this->pixels[$index] = ($srcRed << 16) | ($srcGreen << 8) | $srcBlue;
            return;
        }
        $inverse = 255 - $alpha;
        $dst = $this->pixels[$index];
        $red = ($srcRed * $alpha +
                (($dst >> 16) & 0xff) * $inverse + 127) / 255;
        $green = ($srcGreen * $alpha +
                  (($dst >> 8) & 0xff) * $inverse + 127) / 255;
        $blue = ($srcBlue * $alpha + ($dst & 0xff) * $inverse + 127) / 255;
        $this->pixels[$index] = ((int)$red << 16) | ((int)$green << 8) | (int)$blue;
    }

    public function blendRect(
        int $x,
        int $y,
        int $width,
        int $height,
        int|float $argb
    ): void
    {
        if ($width <= 0 || $height <= 0) {
            return;
        }
        if ($x < 0) {
            $width += $x;
            $x = 0;
        }
        if ($y < 0) {
            $height += $y;
            $y = 0;
        }
        $width = min($width, $this->width - $x);
        $height = min($height, $this->height - $y);
        for ($row = 0; $row < $height; $row++) {
            for ($col = 0; $col < $width; $col++) {
                $this->blendPixel($x + $col, $y + $row, $argb);
            }
        }
    }

    public function drawLine(int $x0, int $y0, int $x1, int $y1, int $color): void
    {
        $code = function (int $x, int $y): int {
            return ($x < 0 ? 1 : ($x >= $this->width ? 2 : 0)) |
                   ($y < 0 ? 4 : ($y >= $this->height ? 8 : 0));
        };
        $ax = $x0;
        $ay = $y0;
        $bx = $x1;
        $by = $y1;
        $clipped = false;
        for ($attempt = 0; $attempt < 16; $attempt++) {
            $ca = $code($ax, $ay);
            $cb = $code($bx, $by);
            if (($ca | $cb) === 0) {
                $clipped = true;
                break;
            }
            if (($ca & $cb) !== 0) {
                return;
            }
            $c = $ca !== 0 ? $ca : $cb;
            if (($c & 4) !== 0) {
                $y = 0;
                $x = $ax + intdiv(($bx - $ax) * ($y - $ay), $by - $ay);
            } elseif (($c & 8) !== 0) {
                $y = $this->height - 1;
                $x = $ax + intdiv(($bx - $ax) * ($y - $ay), $by - $ay);
            } elseif (($c & 2) !== 0) {
                $x = $this->width - 1;
                $y = $ay + intdiv(($by - $ay) * ($x - $ax), $bx - $ax);
            } else {
                $x = 0;
                $y = $ay + intdiv(($by - $ay) * ($x - $ax), $bx - $ax);
            }
            if ($c === $ca) {
                $ax = $x;
                $ay = $y;
            } else {
                $bx = $x;
                $by = $y;
            }
        }
        if (!$clipped) {
            return;
        }
        $dx = abs($bx - $ax);
        $sx = $ax < $bx ? 1 : -1;
        $dy = -abs($by - $ay);
        $sy = $ay < $by ? 1 : -1;
        $error = $dx + $dy;
        while (true) {
            $this->setPixel($ax, $ay, $color);
            if ($ax === $bx && $ay === $by) {
                break;
            }
            $twice = 2 * $error;
            if ($twice >= $dy) {
                $error += $dy;
                $ax += $sx;
            }
            if ($twice <= $dx) {
                $error += $dx;
                $ay += $sy;
            }
        }
    }

    private function ellipse(int $cx, int $cy, int $rx, int $ry, int $color, bool $outline): void
    {
        if ($rx < 0 || $ry < 0 || $rx > 65535 || $ry > 65535) {
            return;
        }
        if ($ry === 0) {
            if ($outline) {
                $this->drawLine($cx - $rx, $cy, $cx + $rx, $cy, $color);
            } else {
                $this->fillRect($cx - $rx, $cy, 2 * $rx + 1, 1, $color);
            }
            return;
        }
        $top = max($cy - $ry, 0);
        $bottom = min($cy + $ry, $this->height - 1);
        $rx2 = $rx * $rx;
        $ry2 = $ry * $ry;
        for ($row = $top; $row <= $bottom; $row++) {
            $dy = abs($row - $cy);
            $dx = (int)sqrt($rx2 * ($ry2 - $dy * $dy) / $ry2);
            if ($outline) {
                $this->setPixel($cx - $dx, $row, $color);
                $this->setPixel($cx + $dx, $row, $color);
            } else {
                $this->fillRect($cx - $dx, $row, 2 * $dx + 1, 1, $color);
            }
        }
    }

    public function fillEllipse(int $cx, int $cy, int $rx, int $ry, int $color): void
    {
        $this->ellipse($cx, $cy, $rx, $ry, $color, false);
    }

    public function drawEllipse(int $cx, int $cy, int $rx, int $ry, int $color): void
    {
        $this->ellipse($cx, $cy, $rx, $ry, $color, true);
    }

    public function fillCircle(int $cx, int $cy, int $radius, int $color): void
    {
        $this->fillEllipse($cx, $cy, $radius, $radius, $color);
    }

    public function drawCircle(int $cx, int $cy, int $radius, int $color): void
    {
        $this->drawEllipse($cx, $cy, $radius, $radius, $color);
    }

    public function drawPolygon(array $points, int $color): void
    {
        $count = count($points);
        if ($count === 1) {
            $this->setPixel($points[0][0], $points[0][1], $color);
            return;
        }
        for ($i = 0; $i < ($count === 2 ? 1 : $count); $i++) {
            $next = ($i + 1) % $count;
            $this->drawLine($points[$i][0], $points[$i][1],
                            $points[$next][0], $points[$next][1], $color);
        }
    }

    public function fillPolygon(array $points, array &$intersections, int $color): int
    {
        $count = count($points);
        if ($count < 3 || count($intersections) < $count) {
            return -22;
        }
        $ys = array_column($points, 1);
        $minY = max(0, min($ys));
        $maxY = min($this->height, max($ys));
        for ($y = $minY; $y < $maxY; $y++) {
            $n = 0;
            for ($i = 0; $i < $count; $i++) {
                $j = ($i + 1) % $count;
                [$x0, $y0] = $points[$i];
                [$x1, $y1] = $points[$j];
                if ($y0 === $y1 || $y < min($y0, $y1) || $y >= max($y0, $y1)) {
                    continue;
                }
                if ($y0 > $y1) {
                    [$x0, $x1, $y0, $y1] = [$x1, $x0, $y1, $y0];
                }
                $dx = $x1 - $x0;
                $numerator = abs($dx) * ($y - $y0);
                $quotient = intdiv($numerator, $y1 - $y0);
                $intersections[$n++] = $dx >= 0
                    ? $x0 + $quotient + ($numerator % ($y1 - $y0) !== 0 ? 1 : 0)
                    : $x0 - $quotient;
            }
            for ($i = 1; $i < $n; $i++) {
                $value = $intersections[$i];
                $j = $i;
                while ($j > 0 && $intersections[$j - 1] > $value) {
                    $intersections[$j] = $intersections[$j - 1];
                    $j--;
                }
                $intersections[$j] = $value;
            }
            for ($i = 0; $i + 1 < $n; $i += 2) {
                $left = $intersections[$i];
                $right = $intersections[$i + 1];
                if ($right > $left) {
                    $this->fillRect($left, $y, $right - $left, 1, $color);
                }
            }
        }
        return 0;
    }

    public function blitRect(
        int $dstX, int $dstY, array $source, int $srcWidth, int $srcHeight,
        int $srcStride, int $srcX, int $srcY, int $width, int $height,
        bool $alphaBlend = false
    ): int {
        if ($srcWidth < 1 || $srcHeight < 1 || $srcStride < $srcWidth ||
            count($source) < ($srcHeight - 1) * $srcStride + $srcWidth) {
            return -22;
        }
        $sx = $srcX;
        $sy = $srcY;
        $dx = $dstX;
        $dy = $dstY;
        $right = min($srcX + $width, $srcWidth);
        $bottom = min($srcY + $height, $srcHeight);
        if ($sx < 0) {
            $dx -= $sx;
            $sx = 0;
        }
        if ($sy < 0) {
            $dy -= $sy;
            $sy = 0;
        }
        if ($sx >= $right || $sy >= $bottom) {
            return 0;
        }
        if ($dx < 0) {
            $sx -= $dx;
            $dx = 0;
        }
        if ($dy < 0) {
            $sy -= $dy;
            $dy = 0;
        }
        $copyW = min($right - $sx, $this->width - $dx);
        $copyH = min($bottom - $sy, $this->height - $dy);
        for ($row = 0; $row < $copyH; $row++) {
            for ($col = 0; $col < $copyW; $col++) {
                $pixel = $source[($sy + $row) * $srcStride + $sx + $col];
                if ($alphaBlend) {
                    $this->blendPixel($dx + $col, $dy + $row, $pixel);
                } else {
                    $this->setPixel($dx + $col, $dy + $row, $pixel);
                }
            }
        }
        return 0;
    }

    public function blitScaled(
        int $dstX, int $dstY, int $dstWidth, int $dstHeight, array $source,
        int $srcWidth, int $srcHeight, int $srcStride, bool $alphaBlend = false
    ): int {
        if ($srcWidth < 1 || $srcHeight < 1 || $srcStride < $srcWidth ||
            count($source) < ($srcHeight - 1) * $srcStride + $srcWidth) {
            return -22;
        }
        if ($dstWidth <= 0 || $dstHeight <= 0) {
            return 0;
        }
        $left = max($dstX, 0);
        $top = max($dstY, 0);
        $right = min($dstX + $dstWidth, $this->width);
        $bottom = min($dstY + $dstHeight, $this->height);
        for ($y = $top; $y < $bottom; $y++) {
            $sy = intdiv(($y - $dstY) * $srcHeight, $dstHeight);
            for ($x = $left; $x < $right; $x++) {
                $sx = intdiv(($x - $dstX) * $srcWidth, $dstWidth);
                $pixel = $source[$sy * $srcStride + $sx];
                if ($alphaBlend) {
                    $this->blendPixel($x, $y, $pixel);
                } else {
                    $this->setPixel($x, $y, $pixel);
                }
            }
        }
        return 0;
    }

    private static function decodeUtf8(string $text, int &$pos): int
    {
        $length = strlen($text);
        $start = $pos;
        $a = ord($text[$start]);
        if ($a < 0x80) {
            $pos = $start + 1;
            return $a;
        }
        if ($a >= 0xC2 && $a <= 0xDF) {
            $count = 2;
            $code = $a - 0xC0;
        } elseif ($a >= 0xE0 && $a <= 0xEF) {
            $count = 3;
            $code = $a - 0xE0;
        } elseif ($a >= 0xF0 && $a <= 0xF4) {
            $count = 4;
            $code = $a - 0xF0;
        } else {
            $pos = $start + 1;
            return 0x3F;
        }
        if ($start + $count > $length) {
            $pos = $start + 1;
            return 0x3F;
        }
        for ($i = 1; $i < $count; $i++) {
            $b = ord($text[$start + $i]);
            if (($b & 0xC0) !== 0x80) {
                $pos = $start + 1;
                return 0x3F;
            }
            $code = $code * 64 + ($b & 0x3F);
        }
        if (($count === 3 && $code < 0x800) ||
            ($count === 4 && $code < 0x10000) ||
            ($code >= 0xD800 && $code <= 0xDFFF) || $code > 0x10FFFF) {
            $pos = $start + $count;
            return 0x3F;
        }
        $pos = $start + $count;
        return $code;
    }

    private static function composeLatin1(int $base, int $mark): int
    {
        static $map = [
            0x410300 => 0x00C0, 0x410301 => 0x00C1, 0x410302 => 0x00C2,
            0x410303 => 0x00C3, 0x410308 => 0x00C4, 0x41030A => 0x00C5,
            0x430327 => 0x00C7,
            0x450300 => 0x00C8, 0x450301 => 0x00C9, 0x450302 => 0x00CA,
            0x450308 => 0x00CB,
            0x490300 => 0x00CC, 0x490301 => 0x00CD, 0x490302 => 0x00CE,
            0x490308 => 0x00CF, 0x4E0303 => 0x00D1,
            0x4F0300 => 0x00D2, 0x4F0301 => 0x00D3, 0x4F0302 => 0x00D4,
            0x4F0303 => 0x00D5, 0x4F0308 => 0x00D6,
            0x550300 => 0x00D9, 0x550301 => 0x00DA, 0x550302 => 0x00DB,
            0x550308 => 0x00DC, 0x590301 => 0x00DD,
            0x610300 => 0x00E0, 0x610301 => 0x00E1, 0x610302 => 0x00E2,
            0x610303 => 0x00E3, 0x610308 => 0x00E4, 0x61030A => 0x00E5,
            0x630327 => 0x00E7,
            0x650300 => 0x00E8, 0x650301 => 0x00E9, 0x650302 => 0x00EA,
            0x650308 => 0x00EB,
            0x690300 => 0x00EC, 0x690301 => 0x00ED, 0x690302 => 0x00EE,
            0x690308 => 0x00EF, 0x6E0303 => 0x00F1,
            0x6F0300 => 0x00F2, 0x6F0301 => 0x00F3, 0x6F0302 => 0x00F4,
            0x6F0303 => 0x00F5, 0x6F0308 => 0x00F6,
            0x750300 => 0x00F9, 0x750301 => 0x00FA, 0x750302 => 0x00FB,
            0x750308 => 0x00FC, 0x790301 => 0x00FD, 0x790308 => 0x00FF,
        ];
        return $map[$base * 65536 + $mark] ?? 0;
    }

    public function drawText(
        array $font,
        int $x,
        int $y,
        string $text,
        int|float $argb
    ): int
    {
        $first = $font['firstChar'] ?? $font['first_char'] ?? -1;
        $count = $font['glyphCount'] ?? $font['glyph_count'] ?? 0;
        $gw = $font['glyphWidth'] ?? $font['glyph_width'] ?? 0;
        $gh = $font['glyphHeight'] ?? $font['glyph_height'] ?? 0;
        $advance = $font['advanceX'] ?? $font['advance_x'] ?? 0;
        $lineHeight = $font['lineHeight'] ?? $font['line_height'] ?? 0;
        $rowStride = $font['rowStrideBytes'] ?? $font['row_stride_bytes'] ?? 0;
        $glyphStride = $font['glyphStrideBytes'] ?? $font['glyph_stride_bytes'] ?? 0;
        $data = $font['data'] ?? [];
        $format = $font['format'] ?? 0;
        $minRow = $format === 1 ? intdiv($gw + 7, 8) : $gw;
        if ($first < 0 || $count < 1 || $gw < 1 || $gh < 1 || $advance < 1 ||
            $lineHeight < 1 || $rowStride < $minRow ||
            $glyphStride < ($gh - 1) * $rowStride + $minRow ||
            ($format !== 0 && $format !== 1) || count($data) < $count * $glyphStride) {
            return -22;
        }
        $originX = $cursorX = $x;
        $cursorY = $y;
        $textAlpha = self::argbChannel($argb, 24);
        $rgb = (self::argbChannel($argb, 16) << 16) |
               (self::argbChannel($argb, 8) << 8) |
               self::argbChannel($argb, 0);
        $pos = 0;
        $length = strlen($text);
        while ($pos < $length) {
            $ch = self::decodeUtf8($text, $pos);
            if ($ch === 13) {
                continue;
            }
            if ($ch === 10) {
                $cursorX = $originX;
                $cursorY += $lineHeight;
                continue;
            }
            if ($ch === 9) {
                $cursorX += $advance * 4;
                continue;
            }
            if ($ch >= 0x300 && $ch <= 0x36F) {
                continue;
            }
            if ($pos < $length) {
                $nextPos = $pos;
                $mark = self::decodeUtf8($text, $nextPos);
                $composed = self::composeLatin1($ch, $mark);
                if ($composed !== 0) {
                    $ch = $composed;
                    $pos = $nextPos;
                }
            }
            if ($ch > 255) {
                $ch = 63;
            }
            if ($ch < $first || $ch >= $first + $count) {
                $ch = 63;
            }
            if ($ch < $first || $ch >= $first + $count) {
                $cursorX += $advance;
                continue;
            }
            $glyph = ($ch - $first) * $glyphStride;
            for ($row = 0; $row < $gh; $row++) {
                for ($col = 0; $col < $gw; $col++) {
                    $mask = $format === 1
                        ? ((($data[$glyph + $row * $rowStride + intdiv($col, 8)] ??
                              0) & (0x80 >> ($col & 7))) ? 255 : 0)
                        : ($data[$glyph + $row * $rowStride + $col] ?? 0);
                    if ($mask !== 0 && $textAlpha !== 0) {
                        $alpha = intdiv($textAlpha * $mask, 255);
                        $this->blendPixel($cursorX + $col, $cursorY + $row,
                                          ($alpha << 24) | $rgb);
                    }
                }
            }
            $cursorX += $advance;
        }
        return 0;
    }

    public function drawTextDefault(
        int $x,
        int $y,
        string $text,
        int|float $argb
    ): int
    {
        $font = require "/APPS/GEMCANVASFONT.PHP";
        return $this->drawText($font, $x, $y, $text, $argb);
    }

    public function presentRect(
        int $window, int $dstX, int $dstY, int $srcX, int $srcY,
        int $width, int $height
    ): int {
        $sx = $srcX;
        $sy = $srcY;
        $dx = $dstX;
        $dy = $dstY;
        $right = min($srcX + $width, $this->width);
        $bottom = min($srcY + $height, $this->height);
        if ($sx < 0) {
            $dx -= $sx;
            $sx = 0;
        }
        if ($sy < 0) {
            $dy -= $sy;
            $sy = 0;
        }
        if ($sx >= $right || $sy >= $bottom) {
            return 0;
        }
        $copyW = $right - $sx;
        $copyH = $bottom - $sy;
        for ($row = 0; $row < $copyH; $row++) {
            $line = [];
            for ($col = 0; $col < $copyW; $col++) {
                $line[] = $this->pixels[($sy + $row) * $this->width + $sx + $col];
            }
            $result = gemini_blit($window, $dx, $dy + $row, $copyW, 1, $line);
            if ($result < 0) {
                return $result;
            }
        }
        return 0;
    }

    public function presentRectAtomic(
        int $window, int $dstX, int $dstY, int $srcX, int $srcY,
        int $width, int $height, array &$scratch
    ): int {
        $sx = $srcX;
        $sy = $srcY;
        $dx = $dstX;
        $dy = $dstY;
        $right = min($srcX + $width, $this->width);
        $bottom = min($srcY + $height, $this->height);
        if ($sx < 0) {
            $dx -= $sx;
            $sx = 0;
        }
        if ($sy < 0) {
            $dy -= $sy;
            $sy = 0;
        }
        if ($sx >= $right || $sy >= $bottom) {
            return 0;
        }
        $copyW = $right - $sx;
        $copyH = $bottom - $sy;
        if ($copyW === $this->width && $sx === 0) {
            return gemini_blit($window, $dx, $dy, $copyW, $copyH, $this->pixels);
        }
        if (count($scratch) < $copyW * $copyH) {
            return -22;
        }
        for ($row = 0; $row < $copyH; $row++) {
            for ($col = 0; $col < $copyW; $col++) {
                $scratch[$row * $copyW + $col] =
                    $this->pixels[($sy + $row) * $this->width + $sx + $col];
            }
        }
        return gemini_blit($window, $dx, $dy, $copyW, $copyH, $scratch);
    }

    public function presentAtomic(int $window, int $x = 0, int $y = 0, array &$scratch = []): int
    {
        return $this->presentRectAtomic(
            $window, $x, $y, 0, 0, $this->width, $this->height, $scratch
        );
    }

    /**
     * Scalable TrueType text. $handle comes from gemini_ttf_init($bytes)
     * (always checked-parsed native side); x,y are the top-left corner of
     * the first typographic line box and $argb is the blend color. Rendering
     * is native: the pixel array round-trips through the engine on each
     * call, so prefer fewer, longer strings over per-glyph calls.
     */
    public function drawTtfText(int $handle, int $x, int $y, float $pixelHeight,
                                string $text, int $argb): bool
    {
        if (!function_exists('gemini_ttf_draw')) {
            return false;
        }
        $result = gemini_ttf_draw($handle, $this->pixels, $this->width,
            $this->height, $x, $y, $pixelHeight, $text, $argb);
        if (!is_array($result)) {
            return false;
        }
        $this->pixels = $result;
        return true;
    }

    public function present(int $window, int $x = 0, int $y = 0): int
    {
        return gemini_blit($window, $x, $y, $this->width, $this->height, $this->pixels);
    }
}
