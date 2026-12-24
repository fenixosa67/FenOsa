// FenOsa · GPL-3.0 · Windows, Linux and tray versions of res/FenOsa.icon/Assets/Flight.svg
#include <QtGui>

enum State { Plain, Off, Connecting, Proxy, Tun };

static QImage render(int n, State state = Plain, bool mono = false) {
    QImage im(n, n, QImage::Format_ARGB32_Premultiplied);
    im.fill(Qt::transparent);
    QPainter p(&im);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(n / 100., n / 100.);
    p.setPen(Qt::NoPen);
    const bool small = n <= 32;
    const bool dot = state >= Connecting;
    // Transparent padding lets the desktop supply its own background.
    QPainterPath mark;
    mark.moveTo(225,823);
    mark.lineTo(356,349);
    mark.quadTo(391,215,529,215);
    mark.lineTo(835,215);
    mark.lineTo(773,302);
    mark.quadTo(738,353,671,353);
    mark.lineTo(532,353);
    mark.quadTo(501,353,492,386);
    mark.lineTo(468,470);
    mark.lineTo(691,470);
    mark.lineTo(632,552);
    mark.quadTo(598,600,541,600);
    mark.lineTo(430,600);
    mark.lineTo(412,660);
    mark.quadTo(377,783,225,823);
    mark.closeSubpath();
    const qreal size = small || mono ? 91 : 85;
    QTransform fit;
    fit.translate(50 - size/2, 50 - size/2);
    fit.scale(size / 610, size / 608);
    fit.translate(-225, -215);
    QLinearGradient wing(7, 93, 59, 7);
    wing.setColorAt(0, QColor("#1045ff"));
    wing.setColorAt(.52, QColor("#157cff"));
    wing.setColorAt(1, QColor("#53bcff"));
    p.setBrush(mono ? QBrush(Qt::black) : QBrush(wing));
    p.drawPath(fit.map(mark));
    if (dot) {
        const QPointF centre = mono ? QPointF(78, 78) : QPointF(76, 76);
        const qreal r = small || mono ? 17 : 13;
        // A gap around the dot keeps it apart from the wing.
        p.setCompositionMode(mono ? QPainter::CompositionMode_Clear : QPainter::CompositionMode_SourceOver);
        p.setBrush(QColor("#141419"));
        p.drawEllipse(centre, r + 6, r + 6);
        p.setCompositionMode(QPainter::CompositionMode_SourceOver);
        p.setBrush(mono ? QColor(Qt::black) : QColor(state == Connecting ? "#ffc266" : state == Proxy ? "#6cc8ff" : "#5cf0b8"));
        p.drawEllipse(centre, r, r);
        if (mono && state != Tun) {
            // One colour has to tell the states apart: connecting is a ring, the proxy a ring with a core, Tun a full dot.
            p.setCompositionMode(QPainter::CompositionMode_Clear);
            p.drawEllipse(centre, r - 7, r - 7);
            p.setCompositionMode(QPainter::CompositionMode_SourceOver);
            if (state == Proxy) p.drawEllipse(centre, 5, 5);
        }
    }
    return im;
}

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    QDir().mkpath("res/public/fenosa");
    const QStringList names{"FenOsa", "Off", "Connecting", "Proxy", "Tun"};
    for (int i = 0; i < names.size(); i++) {
        const auto state = static_cast<State>(i);
        render(512, state).save(i == 0 ? "res/public/FenOsa.png" : "res/public/fenosa/" + names[i] + ".png");
        for (int s = 1; s <= 2; s++) render(18 * s, state, true).save("res/public/fenosa/" + names[i] + (s == 1 ? "-mono.png" : "-mono@2x.png"));
    }
    if (app.arguments().contains("iconset")) {
        QDir().mkpath("build/FenOsa.iconset");
        for (int n : {16, 32, 128, 256, 512})
            for (int s = 1; s <= 2; s++) render(n * s).save(QString("build/FenOsa.iconset/icon_%1x%1%2.png").arg(n).arg(s == 1 ? "" : "@2x"));
    }
    QSaveFile ico("res/FenOsa.ico");
    if (!ico.open(QIODevice::WriteOnly)) return 1;
    QDataStream out(&ico);
    out.setByteOrder(QDataStream::LittleEndian);
    const QList<int> sizes{16, 20, 24, 32, 40, 48, 64, 128, 256};
    out << quint16(0) << quint16(1) << quint16(sizes.size());
    QByteArray images;
    for (int n : sizes) {
        QBuffer buffer;
        buffer.open(QIODevice::WriteOnly);
        render(n).save(&buffer, "PNG");
        out << quint8(n) << quint8(n) << quint16(0) << quint16(1) << quint16(32) << quint32(buffer.size()) << quint32(6 + 16 * sizes.size() + images.size());
        images += buffer.data();
    }
    ico.write(images);
    return ico.commit() ? 0 : 1;
}
