#include "mainwindow.h"
#include <QApplication>
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    QApplication::setFont(QFont("Microsoft JhengHei UI", 9));
    if (QApplication::arguments().contains("--la")) { LaWindow l; l.show(); return QApplication::exec(); }      // 只用實體 LA
    MainWindow w;
    w.show();
    const QStringList a = QApplication::arguments();
    if (a.contains("--keil")) return QApplication::exec();                 // 由 Keil 啟動:韌體會從 Keil 寫入
    if (a.size() < 2 || !w.openFile(a[1])) w.loadDemo();
    return QApplication::exec();
}
