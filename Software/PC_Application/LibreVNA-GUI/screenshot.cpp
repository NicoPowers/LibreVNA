#include "screenshot.h"

#include "preferences.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFileDialog>
#include <QFileInfo>
#include <QLayout>
#include <QPainter>
#include <QPixmap>
#include <QSvgGenerator>
#include <QWidget>

bool RenderWidgetToBytes(QWidget *widget,
                         const QString &format,
                         QByteArray &out,
                         QString *error,
                         QSize overrideSize,
                         QSize *actualSize)
{
    if (!widget) {
        if (error) *error = "Widget is null";
        return false;
    }

    const QString fmt = format.trimmed().toLower();
    if (fmt != "png" && fmt != "svg") {
        if (error) *error = QString("Unsupported screenshot format '%1' (use 'png' or 'svg')").arg(format);
        return false;
    }

    const QSize prevSize = widget->size();
    bool resized = false;
    QSize targetSize = overrideSize.isValid() && !overrideSize.isEmpty() ? overrideSize : widget->size();
    if (targetSize.width() <= 1 || targetSize.height() <= 1) {
        targetSize = widget->sizeHint();
        if (targetSize.width() < 200 || targetSize.height() < 150) {
            targetSize = QSize(1280, 800);
        }
    }
    if (targetSize != prevSize) {
        widget->resize(targetSize);
        resized = true;
    }

    widget->ensurePolished();
    if (widget->layout()) {
        widget->layout()->activate();
    }
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);

    const QSize renderSize = widget->size();
    if (actualSize) {
        *actualSize = renderSize;
    }

    out.clear();
    bool ok = false;
    if (fmt == "png") {
        QPixmap pixmap(renderSize);
        pixmap.fill(widget->palette().color(widget->backgroundRole()));
        widget->render(&pixmap);
        QBuffer buffer(&out);
        buffer.open(QIODevice::WriteOnly);
        ok = pixmap.save(&buffer, "PNG");
        if (!ok && error) {
            *error = "Failed to encode PNG";
        }
    } else {
        QBuffer buffer(&out);
        buffer.open(QIODevice::WriteOnly);
        QSvgGenerator generator;
        generator.setOutputDevice(&buffer);
        generator.setSize(renderSize);
        generator.setViewBox(QRect(QPoint(), renderSize));
        generator.setTitle(QCoreApplication::applicationName());
        generator.setDescription(QString("Created by %1 %2").arg(QCoreApplication::applicationName(), QCoreApplication::applicationVersion()));

        QPainter painter;
        if (painter.begin(&generator)) {
            widget->render(&painter);
            painter.end();
            ok = true;
        } else if (error) {
            *error = "Failed to initialize SVG painter";
        }
    }

    if (resized && prevSize.width() > 0 && prevSize.height() > 0) {
        widget->resize(prevSize);
    }
    return ok;
}

void SaveScreenshot(QWidget *widget)
{
    Q_ASSERT(widget != nullptr);

    const QStringList extensions = QStringList() << "png" << "svg";
    QStringList filters;

    for (const QString& ext: extensions) {
        filters << QString("%1 image files (*.%2)").arg(ext.toUpper(), ext);
    }

    auto& settings = Preferences::getInstance().UISettings;
    const QString filterString = filters.join(";;");
    qsizetype filterIndex = qBound(0, settings.saveImageFilterIndex, filters.size() - 1);
    QString selectedFilter = filters[filterIndex];

    auto filename = QFileDialog::getSaveFileName(nullptr, "Save plot image", settings.Paths.image, filterString, &selectedFilter, Preferences::QFileDialogOptions());
    if(filename.isEmpty()) {
        // aborted selection
        return;
    }

    filterIndex = filters.indexOf(selectedFilter);
    const QString& extension = extensions[filterIndex];
    if(!filename.endsWith(extension)) {
        filename += '.' + extension;
    }

    settings.Paths.image = QFileInfo(filename).path();
    settings.saveImageFilterIndex = filterIndex;

    QByteArray bytes;
    if (RenderWidgetToBytes(widget, extension, bytes)) {
        QFile f(filename);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(bytes);
            f.close();
        }
    }
}
