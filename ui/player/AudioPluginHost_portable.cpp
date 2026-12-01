#include "AudioPluginHost.h"

AudioPluginHost::AudioPluginHost(QObject* parent) : QObject(parent) {}
AudioPluginHost::~AudioPluginHost() { closeAll(); }

tve::AudioPlugin* AudioPluginHost::instance(const QString&, const tve::ClipEffect&, QString* error)
{
    if (error) *error = QStringLiteral("Audio plug-in UI hosting is currently enabled on macOS");
    return nullptr;
}

QVariantList AudioPluginHost::parameters(const QString&, const tve::ClipEffect&) { return {}; }
QString AudioPluginHost::valueText(const QString&, const tve::ClipEffect&, const QString&, double value)
{
    return QString::number(value, 'f', 2);
}

bool AudioPluginHost::openWindow(const QString&, const tve::ClipEffect&, const QString&, QString* error)
{
    if (error) *error = QStringLiteral("Native plug-in windows are currently enabled on macOS");
    return false;
}

bool AudioPluginHost::isWindowOpen(const QString&) const { return false; }
void AudioPluginHost::closeWindow(const QString&) {}
void AudioPluginHost::closeAll() { m_sessions.clear(); }
bool AudioPluginHost::editLive(const QString&, const tve::ClipEffect&, const QString&, double) { return false; }
void AudioPluginHost::sync(const std::function<const tve::ClipEffect*(const QString&)>&) {}
void AudioPluginHost::bring(Session&, const tve::ClipEffect&) {}
void AudioPluginHost::send(const QString&) {}
void AudioPluginHost::dropWindow(Session&) {}
