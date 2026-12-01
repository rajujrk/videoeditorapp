#include "NativeWindow.h"

#include <QWindow>

std::uint32_t nativeWindowNumber(QWindow* window)
{
    return window ? static_cast<std::uint32_t>(window->winId()) : 0;
}

void performAlignmentFeedback()
{
    // Force Touch alignment haptics are macOS-only.
}
