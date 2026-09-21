// SPDX-License-Identifier: GPL-3.0-or-later
#include "pagesound.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QRandomGenerator>
#include <QSoundEffect>
#include <QStandardPaths>
#include <QUrl>

#include <cmath>
#include <vector>

namespace DBooks {

namespace {

constexpr int kRate = 22050;

QByteArray wav(const std::vector<float> &samples)
{
    QByteArray data;
    data.reserve(int(samples.size() * 2));
    for (float s : samples) {
        const qint16 v = qint16(qBound(-1.0f, s, 1.0f) * 32000);
        data.append(char(v & 0xff));
        data.append(char((v >> 8) & 0xff));
    }
    QByteArray out;
    auto u32 = [&out](quint32 v) {
        for (int i = 0; i < 4; ++i)
            out.append(char((v >> (8 * i)) & 0xff));
    };
    auto u16 = [&out](quint16 v) {
        out.append(char(v & 0xff));
        out.append(char(v >> 8));
    };
    out += "RIFF";
    u32(36 + quint32(data.size()));
    out += "WAVEfmt ";
    u32(16);
    u16(1);
    u16(1);
    u32(kRate);
    u32(kRate * 2);
    u16(2);
    u16(16);
    out += "data";
    u32(quint32(data.size()));
    return out + data;
}

// Paper: band-passed noise with a few crackles, swelling as the sheet
// lifts and fading as it lands.
std::vector<float> rustle(quint32 seed, double seconds)
{
    QRandomGenerator rng(seed);
    const int n = int(kRate * seconds);
    std::vector<float> out(static_cast<size_t>(n));
    double low = 0, high = 0, prev = 0;
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / n;
        const double white = rng.generateDouble() * 2 - 1;
        low += (white - low) * 0.35;      // low-pass
        high = 0.92 * (high + low - prev); // high-pass
        prev = low;
        double env = std::sin(M_PI * std::pow(t, 0.7)) * (0.55 + 0.45 * std::sin(t * 23 + seed));
        env *= 1 - t * 0.4;
        double crackle = rng.generateDouble() < 0.004 ? (rng.generateDouble() * 2 - 1) * 0.8 : 0;
        out[size_t(i)] = float(high * env * 0.55 + crackle * env);
    }
    return out;
}

// Cover: a low, short knock.
std::vector<float> knock()
{
    QRandomGenerator rng(7);
    const int n = int(kRate * 0.25);
    std::vector<float> out(static_cast<size_t>(n));
    double low = 0;
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / kRate;
        low += ((rng.generateDouble() * 2 - 1) - low) * 0.08;
        const double tone = std::sin(2 * M_PI * 95 * t) * 0.6 + std::sin(2 * M_PI * 160 * t) * 0.25;
        out[size_t(i)] = float((tone + low * 1.5) * std::exp(-t * 28) * 0.7);
    }
    return out;
}

QUrl writeSound(const QString &name, const std::vector<float> &samples)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/sounds");
    QDir().mkpath(dir);
    const QString path = dir + QLatin1Char('/') + name;
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(wav(samples));
    return QUrl::fromLocalFile(path);
}

} // namespace

PageSound::PageSound(QObject *parent)
    : QObject(parent)
{
    // Three variants so consecutive pages do not sound identical.
    for (int i = 0; i < 3; ++i) {
        m_page[i] = new QSoundEffect(this);
        m_page[i]->setSource(writeSound(QStringLiteral("page%1.wav").arg(i), rustle(11 + i * 31, 0.42 + i * 0.05)));
        m_page[i]->setVolume(0.45f);
    }
    m_cover = new QSoundEffect(this);
    m_cover->setSource(writeSound(QStringLiteral("cover.wav"), knock()));
    m_cover->setVolume(0.6f);
    // Report sounds the audio system cannot load (the reader works without them).
    for (QSoundEffect *e : {m_page[0], m_page[1], m_page[2], m_cover})
        connect(e, &QSoundEffect::statusChanged, this, [e] {
            if (e->status() == QSoundEffect::Error)
                qWarning() << "D-Books: sound could not be loaded:" << e->source().toLocalFile();
            else if (e->status() == QSoundEffect::Ready && qEnvironmentVariableIsSet("DBOOKS_SOUND_DEBUG"))
                qInfo() << "D-Books: sound ready:" << e->source().fileName();
        });
}

void PageSound::playPage()
{
    if (!m_enabled)
        return;
    m_page[m_next]->play();
    m_next = (m_next + 1) % 3;
}

void PageSound::playCover()
{
    if (m_enabled)
        m_cover->play();
}

} // namespace DBooks
