// Owner: Farooq, 242751
#pragma once
#include "engine_bridge.hpp"
#include <QWidget>
#include <QStringList>
#include <QStringConverter>
#include <QColor>
#include <functional>

class QTextEdit;
class QLineEdit;
class QLabel;
class QStandardItemModel;
class QTableView;
class QEvent;
class TerminalTab : public QWidget {
public:
    explicit TerminalTab(EngineBridge& engine,QWidget* parent=nullptr);
    void consumeStdout(const QByteArray& bytes);
    void consumeStderr(const QByteArray& bytes);
    void backendProblem(const QString& text);
    void setOnline(bool online);

    void setRtLane(bool enabled, QString mode,
                   int priority, QString program) {
        rtEnabled_ = enabled;
        rtMode_ = mode;
        rtPriority_ = priority;
        rtProgram_ = program;
    }
    std::function<void()> exitRequested;
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
private:
    EngineBridge& engine_;

    bool rtEnabled_ = false;
    QString rtMode_ = "rr";
    int rtPriority_ = 5;
    QString rtProgram_;
    QTextEdit* output_;
    QLineEdit* input_;
    QLabel *result_,*status_;
    QTableView* stages_;
    QStandardItemModel* stageModel_;
    QByteArray errors_;
    QStringDecoder decoder_{QStringDecoder::Utf8};
    QStringList history_;
    int historyIndex_=0;
    QString draft_;
    bool online_=false;
    void run();
    void append(const QString& text,const QColor& color);
    void handleLine(const QByteArray& line);
};
