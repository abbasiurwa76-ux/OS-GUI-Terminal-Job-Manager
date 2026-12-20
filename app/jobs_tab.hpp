// Owner: Urwa, 242703
#pragma once
#include "engine_bridge.hpp"
#include <QWidget>
#include <QHash>
#include <QList>
#include <QStringList>
#include <functional>
class QLineEdit;
class QTableView;
class QStandardItemModel;
class QPlainTextEdit;
class QLabel;
class QSpinBox;
class QComboBox;
class JobsTab : public QWidget {
public:
    explicit JobsTab(EngineBridge& engine,QWidget* parent=nullptr);
    void consume(const QByteArray& bytes);
    void consumeError(const QByteArray& bytes);
    void setOnline(bool online);
    void backendProblem(const QString& text);
    std::function<void(int,int)> countsChanged;
private:
    EngineBridge& engine_;
    QTableView* table_;
    QStandardItemModel* model_;
    QLineEdit* command_;
    QPlainTextEdit* log_;
    QLabel *status_,*summary_,*slice_,*selected_;
    QLabel* rtStatus_ = nullptr;
    QPlainTextEdit* safety_ = nullptr;
    QSpinBox* priority_;
    QComboBox* policy_;
    QByteArray buffer_,errors_;
    QList<QByteArray> pendingRows_;
    QHash<QString,QString> logs_;
    bool collecting_=false,updating_=false,online_=false;
    void handle(const QByteArray& line);
    void render();
    void selectionChanged();
    void action(const QString& verb);
    void submit();
};
