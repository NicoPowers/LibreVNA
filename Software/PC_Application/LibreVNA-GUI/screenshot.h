#ifndef SCREENSHOT_H
#define SCREENSHOT_H

#include <QByteArray>
#include <QSize>
#include <QString>

class QWidget;

void SaveScreenshot(QWidget *widget);
bool RenderWidgetToBytes(QWidget *widget,
                         const QString &format,
                         QByteArray &out,
                         QString *error = nullptr,
                         QSize overrideSize = QSize(),
                         QSize *actualSize = nullptr);

#endif // SCREENSHOT_H
