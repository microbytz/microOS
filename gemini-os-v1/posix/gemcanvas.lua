local utf8Compose = {
    [0x410300] = 0x00C0, [0x410301] = 0x00C1, [0x410302] = 0x00C2,
    [0x410303] = 0x00C3, [0x410308] = 0x00C4, [0x41030A] = 0x00C5,
    [0x430327] = 0x00C7,
    [0x450300] = 0x00C8, [0x450301] = 0x00C9, [0x450302] = 0x00CA,
    [0x450308] = 0x00CB,
    [0x490300] = 0x00CC, [0x490301] = 0x00CD, [0x490302] = 0x00CE,
    [0x490308] = 0x00CF, [0x4E0303] = 0x00D1,
    [0x4F0300] = 0x00D2, [0x4F0301] = 0x00D3, [0x4F0302] = 0x00D4,
    [0x4F0303] = 0x00D5, [0x4F0308] = 0x00D6,
    [0x550300] = 0x00D9, [0x550301] = 0x00DA, [0x550302] = 0x00DB,
    [0x550308] = 0x00DC, [0x590301] = 0x00DD,
    [0x610300] = 0x00E0, [0x610301] = 0x00E1, [0x610302] = 0x00E2,
    [0x610303] = 0x00E3, [0x610308] = 0x00E4, [0x61030A] = 0x00E5,
    [0x630327] = 0x00E7,
    [0x650300] = 0x00E8, [0x650301] = 0x00E9, [0x650302] = 0x00EA,
    [0x650308] = 0x00EB,
    [0x690300] = 0x00EC, [0x690301] = 0x00ED, [0x690302] = 0x00EE,
    [0x690308] = 0x00EF, [0x6E0303] = 0x00F1,
    [0x6F0300] = 0x00F2, [0x6F0301] = 0x00F3, [0x6F0302] = 0x00F4,
    [0x6F0303] = 0x00F5, [0x6F0308] = 0x00F6,
    [0x750300] = 0x00F9, [0x750301] = 0x00FA, [0x750302] = 0x00FB,
    [0x750308] = 0x00FC, [0x790301] = 0x00FD, [0x790308] = 0x00FF
}

local MAX_BLIT_PIXELS = 4194304

local function decodeUtf8(text, pos)
    local a = text:byte(pos)
    if not a then return 0x3F, pos + 1 end
    if a < 0x80 then return a, pos + 1 end
    local count, code
    if a >= 0xC2 and a <= 0xDF then count, code = 2, a - 0xC0
    elseif a >= 0xE0 and a <= 0xEF then count, code = 3, a - 0xE0
    elseif a >= 0xF0 and a <= 0xF4 then count, code = 4, a - 0xF0
    else return 0x3F, pos + 1 end
    if pos + count - 1 > #text then return 0x3F, pos + 1 end
    for i = 1, count - 1 do
        local b = text:byte(pos + i)
        if not b or b < 0x80 or b > 0xBF then return 0x3F, pos + 1 end
        code = code * 64 + b - 0x80
    end
    if (count == 3 and code < 0x800) or
       (count == 4 and code < 0x10000) or
       (code >= 0xD800 and code <= 0xDFFF) or code > 0x10FFFF then
        return 0x3F, pos + count
    end
    return code, pos + count
end

function gemini.newCanvas(width, height, pixels)
    if type(width) ~= "number" or type(height) ~= "number" or
       width < 1 or height < 1 or width > 65535 or height > 65535 or
       width ~= math.floor(width) or height ~= math.floor(height) or
       width > math.floor(MAX_BLIT_PIXELS / height) or type(pixels) ~= "table" or
       #pixels < width * height then
        return nil
    end
    local canvas = {}
    local canvasWidth, canvasHeight, canvasPixels = width, height, pixels
    function canvas:width() return canvasWidth end
    function canvas:height() return canvasHeight end
    function canvas:clear(color)
        color = color % 0x1000000
        for i = 1, canvasWidth * canvasHeight do canvasPixels[i] = color end
    end
    function canvas:setPixel(x, y, color)
        x, y = math.floor(x), math.floor(y)
        if x < 0 or y < 0 or x >= canvasWidth or y >= canvasHeight then return end
        canvasPixels[y * canvasWidth + x + 1] = color % 0x1000000
    end
    function canvas:fillRect(x, y, width, height, color)
        x, y = math.floor(x), math.floor(y)
        width, height = math.floor(width), math.floor(height)
        if width <= 0 or height <= 0 then return end
        if x < 0 then width = width + x; x = 0 end
        if y < 0 then height = height + y; y = 0 end
        if x >= canvasWidth or y >= canvasHeight or width <= 0 or height <= 0 then return end
        if width > canvasWidth - x then width = canvasWidth - x end
        if height > canvasHeight - y then height = canvasHeight - y end
        color = color % 0x1000000
        for row = y, y + height - 1 do
            for col = x, x + width - 1 do
                canvasPixels[row * canvasWidth + col + 1] = color
            end
        end
    end
    function canvas:drawRect(x, y, width, height, color)
        x, y = math.floor(x), math.floor(y)
        width, height = math.floor(width), math.floor(height)
        if width <= 0 or height <= 0 then return end
        self:fillRect(x, y, width, 1, color)
        if height > 1 then self:fillRect(x, y + 0.0 + height - 1, width, 1, color) end
        if height > 2 then
            self:fillRect(x, y + 1, 1, height - 2, color)
            self:fillRect(x + 0.0 + width - 1, y + 1, 1, height - 2, color)
        end
    end
    function canvas:blendPixel(x, y, argb)
        x, y = math.floor(x), math.floor(y)
        if x < 0 or y < 0 or x >= canvasWidth or y >= canvasHeight then return end
        local index = y * canvasWidth + x + 1
        local alpha = math.floor(argb / 0x1000000) % 256
        if alpha == 0 then return end
        if alpha == 255 then
            canvasPixels[index] = argb % 0x1000000
        else
            local inverse = 255 - alpha
            local dst = canvasPixels[index]
            local sr, sg, sb = math.floor(argb / 0x10000) % 256,
                               math.floor(argb / 0x100) % 256, argb % 256
            local dr, dg, db = math.floor(dst / 0x10000) % 256,
                               math.floor(dst / 0x100) % 256, dst % 256
            local r = math.floor((sr * alpha + dr * inverse + 127) / 255)
            local g = math.floor((sg * alpha + dg * inverse + 127) / 255)
            local b = math.floor((sb * alpha + db * inverse + 127) / 255)
            canvasPixels[index] = r * 0x10000 + g * 0x100 + b
        end
    end
    function canvas:blendRect(x, y, width, height, argb)
        x, y = math.floor(x), math.floor(y)
        width, height = math.floor(width), math.floor(height)
        if width <= 0 or height <= 0 then return end
        if x < 0 then width = width + x; x = 0 end
        if y < 0 then height = height + y; y = 0 end
        if x >= canvasWidth or y >= canvasHeight or width <= 0 or height <= 0 then return end
        if width > canvasWidth - x then width = canvasWidth - x end
        if height > canvasHeight - y then height = canvasHeight - y end
        for row = y, y + height - 1 do
            for col = x, x + width - 1 do self:blendPixel(col, row, argb) end
        end
    end
    function canvas:drawLine(x0, y0, x1, y1, color)
        local ax, ay, bx, by = x0, y0, x1, y1
        local function code(x, y)
            local c = 0
            if x < 0 then c = c + 1 elseif x >= canvasWidth then c = c + 2 end
            if y < 0 then c = c + 4 elseif y >= canvasHeight then c = c + 8 end
            return c
        end
        local function shares(ca, cb, bit)
            return math.floor(ca / bit) % 2 == 1 and math.floor(cb / bit) % 2 == 1
        end
        local clipped = false
        for _ = 1, 16 do
            local ca, cb = code(ax, ay), code(bx, by)
            if ca == 0 and cb == 0 then clipped = true; break end
            if shares(ca, cb, 1) or shares(ca, cb, 2) or
               shares(ca, cb, 4) or shares(ca, cb, 8) then return end
            if ca ~= 0 then
                local x, y, dx, dy = ax, ay, bx - ax, by - ay
                if ca >= 8 then y = canvasHeight - 1; x = ax + dx * (y - ay) / dy
                elseif ca >= 4 then y = 0; x = ax + dx * (y - ay) / dy
                elseif ca >= 2 then x = canvasWidth - 1; y = ay + dy * (x - ax) / dx
                else x = 0; y = ay + dy * (x - ax) / dx end
                ax, ay = math.floor(x), math.floor(y)
            else
                local x, y, dx, dy = bx, by, ax - bx, ay - by
                if cb >= 8 then y = canvasHeight - 1; x = bx + dx * (y - by) / dy
                elseif cb >= 4 then y = 0; x = bx + dx * (y - by) / dy
                elseif cb >= 2 then x = canvasWidth - 1; y = by + dy * (x - bx) / dx
                else x = 0; y = by + dy * (x - bx) / dx end
                bx, by = math.floor(x), math.floor(y)
            end
        end
        if not clipped then return end
        local dx, sx = math.abs(bx - ax), ax < bx and 1 or -1
        local dy, sy = -math.abs(by - ay), ay < by and 1 or -1
        local err = dx + dy
        while true do
            self:setPixel(ax, ay, color)
            if ax == bx and ay == by then break end
            local twice = 2 * err
            if twice >= dy then err = err + dy; ax = ax + sx end
            if twice <= dx then err = err + dx; ay = ay + sy end
        end
    end
    local function ellipse(canvas_self, cx, cy, rx, ry, color, outline)
        rx, ry = math.floor(rx), math.floor(ry)
        if rx < 0 or ry < 0 or rx > 65535 or ry > 65535 then return end
        if ry == 0 then
            if outline then canvas_self:drawLine(cx - rx, cy, cx + rx, cy, color)
            else canvas_self:fillRect(cx - rx, cy, 2 * rx + 1, 1, color) end
            return
        end
        local top, bottom = math.max(cy - ry, 0), math.min(cy + ry, canvasHeight - 1)
        local rx2, ry2 = rx * rx, ry * ry
        for row = top, bottom do
            local dy = math.abs(row - cy)
            local dx = math.floor(math.sqrt(rx2 * (ry2 - dy * dy) / ry2))
            if outline then
                canvas_self:setPixel(cx - dx, row, color)
                canvas_self:setPixel(cx + dx, row, color)
            else
                canvas_self:fillRect(cx - dx, row, 2 * dx + 1, 1, color)
            end
        end
    end
    function canvas:fillEllipse(cx, cy, rx, ry, color)
        ellipse(self, math.floor(cx), math.floor(cy), rx, ry, color, false)
    end
    function canvas:drawEllipse(cx, cy, rx, ry, color)
        ellipse(self, math.floor(cx), math.floor(cy), rx, ry, color, true)
    end
    function canvas:fillCircle(cx, cy, radius, color)
        self:fillEllipse(cx, cy, radius, radius, color)
    end
    function canvas:drawCircle(cx, cy, radius, color)
        self:drawEllipse(cx, cy, radius, radius, color)
    end
    function canvas:drawPolygon(points, color)
        if type(points) ~= "table" or #points == 0 then return end
        if #points == 1 then
            self:setPixel(points[1][1], points[1][2], color)
            return
        end
        local edges = #points == 2 and 1 or #points
        for i = 1, edges do
            local j = i % #points + 1
            self:drawLine(points[i][1], points[i][2], points[j][1], points[j][2], color)
        end
    end
    function canvas:fillPolygon(points, intersections, color)
        if type(points) ~= "table" or #points < 3 or type(intersections) ~= "table" or
           #intersections < #points then return -22 end
        local minY, maxY = points[1][2], points[1][2]
        for i = 2, #points do
            minY = math.min(minY, points[i][2])
            maxY = math.max(maxY, points[i][2])
        end
        for y = math.max(0, minY), math.min(canvasHeight, maxY) - 1 do
            local count = 0
            for i = 1, #points do
                local j = i % #points + 1
                local x0, y0, x1, y1 = points[i][1], points[i][2], points[j][1], points[j][2]
                if y0 ~= y1 and y >= math.min(y0, y1) and y < math.max(y0, y1) then
                    count = count + 1
                    local ex0, ey0, ex1, ey1 = x0, y0, x1, y1
                    if ey0 > ey1 then ex0, ex1, ey0, ey1 = ex1, ex0, ey1, ey0 end
                    local dx, numerator, denominator = ex1 - ex0, y - ey0, ey1 - ey0
                    local product = math.abs(dx) * numerator
                    local quotient = math.floor(product / denominator)
                    if dx >= 0 then
                        intersections[count] = ex0 + quotient +
                            (product % denominator ~= 0 and 1 or 0)
                    else
                        intersections[count] = ex0 - quotient
                    end
                end
            end
            for i = 2, count do
                local value, j = intersections[i], i
                while j > 1 and intersections[j - 1] > value do
                    intersections[j] = intersections[j - 1]
                    j = j - 1
                end
                intersections[j] = value
            end
            for i = 1, count - 1, 2 do
                local left, right = intersections[i], intersections[i + 1]
                if right > left then self:fillRect(left, y, right - left, 1, color) end
            end
        end
        return 0
    end
    function canvas:blitRect(dstX, dstY, source, srcWidth, srcHeight, srcStride,
                             srcX, srcY, width, height, alphaBlend)
        srcStride, srcX, srcY = srcStride or srcWidth, srcX or 0, srcY or 0
        if type(source) ~= "table" or srcWidth <= 0 or srcHeight <= 0 or
           srcStride < srcWidth or #source < (srcHeight - 1) * srcStride + srcWidth then
            return -22
        end
        local sx, sy, dx, dy = srcX, srcY, dstX, dstY
        local right, bottom = srcX + width, srcY + height
        if sx < 0 then dx = dx - sx; sx = 0 end
        if sy < 0 then dy = dy - sy; sy = 0 end
        right, bottom = math.min(right, srcWidth), math.min(bottom, srcHeight)
        if sx >= right or sy >= bottom then return 0 end
        if dx < 0 then sx = sx - dx; dx = 0 end
        if dy < 0 then sy = sy - dy; dy = 0 end
        if dx >= canvasWidth or dy >= canvasHeight or sx >= right or sy >= bottom then return 0 end
        local copyW = math.min(right - sx, canvasWidth - dx)
        local copyH = math.min(bottom - sy, canvasHeight - dy)
        for row = 0, copyH - 1 do
            for col = 0, copyW - 1 do
                local color = source[(sy + row) * srcStride + sx + col + 1]
                if alphaBlend then self:blendPixel(dx + col, dy + row, color)
                else self:setPixel(dx + col, dy + row, color) end
            end
        end
        return 0
    end
    function canvas:blit(dstX, dstY, source, srcWidth, srcHeight, srcStride)
        return self:blitRect(dstX, dstY, source, srcWidth, srcHeight,
                             srcStride, 0, 0, srcWidth, srcHeight, false)
    end
    function canvas:blendBlit(dstX, dstY, source, srcWidth, srcHeight, srcStride)
        return self:blitRect(dstX, dstY, source, srcWidth, srcHeight,
                             srcStride, 0, 0, srcWidth, srcHeight, true)
    end
    function canvas:blitScaled(dstX, dstY, dstWidth, dstHeight,
                               source, srcWidth, srcHeight, srcStride, alphaBlend)
        srcStride = srcStride or srcWidth
        if type(source) ~= "table" or srcWidth <= 0 or srcHeight <= 0 or
           srcStride < srcWidth or #source < (srcHeight - 1) * srcStride + srcWidth then
            return -22
        end
        if dstWidth <= 0 or dstHeight <= 0 then return 0 end
        local left, top = math.max(dstX, 0), math.max(dstY, 0)
        local right = math.min(dstX + dstWidth, canvasWidth)
        local bottom = math.min(dstY + dstHeight, canvasHeight)
        for y = top, bottom - 1 do
            local sy = math.floor((y - dstY) * srcHeight / dstHeight)
            for x = left, right - 1 do
                local sx = math.floor((x - dstX) * srcWidth / dstWidth)
                local pixel = source[sy * srcStride + sx + 1]
                if alphaBlend then self:blendPixel(x, y, pixel) else self:setPixel(x, y, pixel) end
            end
        end
        return 0
    end
    function canvas:blendBlitScaled(...)
        local args = {...}
        args[#args + 1] = true
        return self:blitScaled(unpack(args))
    end
    function canvas:drawText(font, x, y, text, argb)
        if type(font) ~= "table" or type(font.data) ~= "table" or type(text) ~= "string" then
            return -22
        end
        local first, count = font.firstChar or font.first_char, font.glyphCount or font.glyph_count
        local gw, gh = font.glyphWidth or font.glyph_width, font.glyphHeight or font.glyph_height
        local advance, lineHeight = font.advanceX or font.advance_x, font.lineHeight or font.line_height
        local rowStride, glyphStride = font.rowStrideBytes or font.row_stride_bytes,
                                       font.glyphStrideBytes or font.glyph_stride_bytes
        local format = font.format or 0
        if not first or not count or not gw or not gh or not advance or not lineHeight or
           not rowStride or not glyphStride or count < 1 or gw < 1 or gh < 1 or
           (format ~= 0 and format ~= 1) or
           rowStride < (format == 1 and math.floor((gw + 7) / 8) or gw) or
           glyphStride < (gh - 1) * rowStride +
               (format == 1 and math.floor((gw + 7) / 8) or gw) or
           #font.data < count * glyphStride then return -22 end
        local originX, cursorX, cursorY = x, x, y
        local textAlpha = math.floor(argb / 0x1000000) % 256
        local pos = 1
        while pos <= #text do
            local ch
            ch, pos = decodeUtf8(text, pos)
            if ch == 13 then
            elseif ch == 10 then cursorX, cursorY = originX, cursorY + lineHeight
            elseif ch == 9 then cursorX = cursorX + advance * 4
            else
                if ch >= 0x300 and ch <= 0x36F then
                    -- Unsupported combining marks do not consume another cell.
                else
                if pos <= #text then
                    local mark, afterMark = decodeUtf8(text, pos)
                    local composed = utf8Compose[ch * 65536 + mark]
                    if composed then ch, pos = composed, afterMark end
                end
                if ch > 255 then ch = 63 end
                if ch < first or ch >= first + count then
                    ch = (63 >= first and 63 < first + count) and 63 or nil
                end
                if ch == nil then
                    cursorX = cursorX + advance
                else
                local glyph = (ch - first) * glyphStride
                if textAlpha ~= 0 then
                    for row = 0, gh - 1 do
                        for col = 0, gw - 1 do
                            local mask
                            if format == 1 then
                                local byte = font.data[glyph + row * rowStride + math.floor(col / 8) + 1] or 0
                                mask = math.floor(byte / (2 ^ (7 - col % 8))) % 2 == 1 and 255 or 0
                            else
                                mask = font.data[glyph + row * rowStride + col + 1] or 0
                            end
                            if mask ~= 0 then
                                local alpha = math.floor(textAlpha * mask / 255)
                                self:blendPixel(cursorX + col, cursorY + row,
                                                alpha * 0x1000000 + (argb % 0x1000000))
                            end
                        end
                    end
                end
                cursorX = cursorX + advance
                end
                end
            end
        end
        return 0
    end
    function canvas:drawTextDefault(x, y, text, argb)
        if not gemini.canvasDefaultFont then
            local ok, font = pcall(dofile, "/APPS/GEMCANVASFONT.LUA")
            if not ok then return -22 end
            gemini.canvasDefaultFont = font
        end
        return self:drawText(gemini.canvasDefaultFont, x, y, text, argb)
    end
    function canvas:presentRect(win, dstX, dstY, srcX, srcY, width, height)
        srcX, srcY = srcX or 0, srcY or 0
        local sx, sy, dx, dy = srcX, srcY, dstX, dstY
        local right, bottom = srcX + width, srcY + height
        if sx < 0 then dx = dx - sx; sx = 0 end
        if sy < 0 then dy = dy - sy; sy = 0 end
        right, bottom = math.min(right, canvasWidth), math.min(bottom, canvasHeight)
        if sx >= right or sy >= bottom then return 0 end
        local copyW, copyH = right - sx, bottom - sy
        local result = 0
        for row = 0, copyH - 1 do
            local line = {}
            for col = 0, copyW - 1 do
                line[col + 1] = canvasPixels[(sy + row) * canvasWidth + sx + col + 1]
            end
            result = gemini.blit(win, dx, dy + row, copyW, 1, line)
            if result < 0 then return result end
        end
        return result
    end
    function canvas:presentRectAtomic(win, dstX, dstY, srcX, srcY,
                                      width, height, scratch)
        srcX, srcY = srcX or 0, srcY or 0
        local sx, sy, dx, dy = srcX, srcY, dstX, dstY
        local right, bottom = srcX + width, srcY + height
        if sx < 0 then dx = dx - sx; sx = 0 end
        if sy < 0 then dy = dy - sy; sy = 0 end
        right, bottom = math.min(right, canvasWidth), math.min(bottom, canvasHeight)
        if sx >= right or sy >= bottom then return 0 end
        local copyW, copyH = right - sx, bottom - sy
        if copyW == canvasWidth and sx == 0 then
            return gemini.blit(win, dx, dy, copyW, copyH, canvasPixels)
        end
        if type(scratch) ~= "table" or #scratch < copyW * copyH then return -22 end
        for row = 0, copyH - 1 do
            for col = 0, copyW - 1 do
                scratch[row * copyW + col + 1] =
                    canvasPixels[(sy + row) * canvasWidth + sx + col + 1]
            end
        end
        return gemini.blit(win, dx, dy, copyW, copyH, scratch)
    end
    function canvas:presentAtomic(win, x, y, scratch)
        return self:presentRectAtomic(win, x or 0, y or 0, 0, 0,
                                      canvasWidth, canvasHeight, scratch)
    end
    -- Scalable TrueType text. handle comes from gemini.ttfInit(fontBytes)
    -- (always checked-parsed native side); x,y are the top-left corner of
    -- the first typographic line box and color is ARGB. Rendering is native:
    -- the pixel table is copied into the engine and back on each call, so
    -- prefer fewer, longer strings over per-glyph calls.
    function canvas:drawTtfText(handle, x, y, pixelHeight, text, argb)
        if type(handle) ~= "number" or type(text) ~= "string" then
            return -22
        end
        return gemini.ttfDraw(handle, canvasPixels, canvasWidth, canvasHeight,
            math.floor(x), math.floor(y), pixelHeight + 0.0, text, argb)
    end
    function canvas:present(win, x, y)
        return gemini.blit(win, x or 0, y or 0,
                           canvasWidth, canvasHeight, canvasPixels)
    end
    return canvas
end
