#include "MicrophoneAccess.h"

#include <QMetaObject>

MicrophoneAccess microphoneAccess()
{
    return MicrophoneAccess::Granted;
}

void requestMicrophoneAccess(QObject* context, std::function<void(bool granted)> done)
{
    if (!done)
        return;
    if (context) {
        QMetaObject::invokeMethod(context, [done = std::move(done)] { done(true); }, Qt::QueuedConnection);
    } else {
        done(true);
    }
}
