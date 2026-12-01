#pragma once

#include "decode/PixelBuffer.h"
#include "model/Colour.h"

namespace tve {

// A picture's colour space as its file tags it (FFmpeg's AVColorPrimaries and
// AVColorTransferCharacteristic values): untagged and unknown values read as SDR Rec.709.
ColourSpace colourFromTags(int primaries, int transfer);

// The same on a pixel buffer: CoreVideo attachments on macOS, or stored directly on the
// portable PixelBuffer on Windows and Linux.
void tagBuffer(PixelBufferRef buffer, ColourSpace colour);
ColourSpace bufferColour(PixelBufferRef buffer);

} // namespace tve
