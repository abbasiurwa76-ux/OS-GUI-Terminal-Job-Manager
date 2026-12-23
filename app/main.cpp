// Owner: Farooq, 242751
#include "mainwindow.hpp"
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QMessageBox>
#include <QPalette>
#include <QStyleFactory>

int main(int argc,char** argv){
    QApplication app(argc,argv);
    app.setApplicationName("GTJM");
    app.setOrganizationName("G1-OS-Lab");
    app.setStyle(QStyleFactory::create("Fusion"));
    QPalette palette;
    palette.setColor(QPalette::Window,QColor("#0F172A"));
    palette.setColor(QPalette::WindowText,QColor("#E2E8F0"));
    palette.setColor(QPalette::Base,QColor("#111C30"));
    palette.setColor(QPalette::AlternateBase,QColor("#1E293B"));
    palette.setColor(QPalette::Text,QColor("#E2E8F0"));
    palette.setColor(QPalette::Button,QColor("#1E293B"));
    palette.setColor(QPalette::ButtonText,QColor("#E2E8F0"));
    palette.setColor(QPalette::Highlight,QColor("#334D73"));
    palette.setColor(QPalette::HighlightedText,QColor("#FFFFFF"));
    app.setPalette(palette);
    QStringList families=QFontDatabase::families();
    QFont font(families.contains("Inter")?"Inter":families.contains("Segoe UI")?"Segoe UI":"Sans Serif",10);
    app.setFont(font);
    QString guiDir=QCoreApplication::applicationDirPath();
    QString root=qEnvironmentVariable("GTJM_ROOT",QDir::cleanPath(guiDir+"/.."));
    QFile qss(guiDir+"/style.qss");
    if(qss.open(QIODevice::ReadOnly))app.setStyleSheet(QString::fromUtf8(qss.readAll()));
    MainWindow window(root);
    QString error;
    if(!window.prepare(error)){QMessageBox::critical(nullptr,"GTJM startup",error);return 1;}
    window.show();
    window.launch();
    return app.exec();
}
