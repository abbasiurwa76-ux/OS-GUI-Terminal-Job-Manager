// Owner: Muhammad Farooq, 242751
#pragma once

#include "../extra-feature/system_monitor.hpp"

#include <QWidget>
#include <QLabel>
#include <QFrame>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QTimer>
#include <QTableWidget>
#include <QHeaderView>
#include <QPainter>
#include <QColor>
#include <QPen>
#include <QList>
#include <QPointF>
#include <QDateTime>

#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QValueAxis>
#include <QtCharts/QLegend>

#include <deque>

class DashboardTab : public QWidget {
private:
    system_monitor::Monitor monitor_;

    QLabel* cpuValue_ = nullptr;
    QLabel* ramValue_ = nullptr;
    QLabel* processValue_ = nullptr;
    QLabel* zombieValue_ = nullptr;

    QLabel* stateValue_ = nullptr;
    QLabel* ramDetail_ = nullptr;
    QLabel* updated_ = nullptr;

    QLineSeries* cpuSeries_ = nullptr;
    QLineSeries* ramSeries_ = nullptr;

    QTableWidget* zombieTable_ = nullptr;
    QTimer* timer_ = nullptr;

    std::deque<double> cpuHistory_;
    std::deque<double> ramHistory_;

    unsigned long long lastGeneration_ = 0;

    static QLabel* heading(
        const QString& text,
        int size = 19
    ) {
        auto* label = new QLabel(text);

        label->setStyleSheet(
            QString("color:#A78BFA;"
                    "font-size:%1px;"
                    "font-weight:bold;").arg(size)
        );

        return label;
    }

    static QFrame* metricCard(
        const QString& name,
        QLabel*& value,
        const QString& color
    ) {
        auto* card = new QFrame;

        card->setObjectName("card");
        card->setMinimumHeight(105);

        auto* layout = new QVBoxLayout(card);

        layout->setContentsMargins(
            16, 12, 16, 12
        );

        auto* title = new QLabel(name);

        title->setStyleSheet(
            "color:#94A3B8;font-weight:bold;"
        );

        value = new QLabel("Calculating...");

        value->setStyleSheet(
            "color:" + color +
            ";font-size:30px;font-weight:bold;"
        );

        layout->addWidget(title);
        layout->addWidget(value);

        return card;
    }

    static QChartView* makeChart(
        const QString& title,
        const QString& color,
        QLineSeries*& series
    ) {
        auto* chart = new QChart;

        chart->setTheme(QChart::ChartThemeDark);

        chart->setTitle(title);

        chart->setBackgroundBrush(
            QColor("#1E293B")
        );

        chart->setTitleBrush(
            QColor("#E2E8F0")
        );

        chart->setAnimationOptions(
            QChart::NoAnimation
        );

        series = new QLineSeries;

        series->setPen(
            QPen(QColor(color), 2.5)
        );

        chart->addSeries(series);

        auto* x = new QValueAxis;

        x->setRange(0, 59);
        x->setTickCount(7);
        x->setLabelFormat("%.0f");
        x->setTitleText("Recent samples");

        auto* y = new QValueAxis;

        y->setRange(0, 100);
        y->setTickCount(6);
        y->setLabelFormat("%.0f");
        y->setTitleText("Utilization (%)");

        x->setGridLineColor(QColor("#334155"));
        y->setGridLineColor(QColor("#334155"));

        x->setLabelsColor(QColor("#94A3B8"));
        y->setLabelsColor(QColor("#94A3B8"));

        chart->addAxis(x, Qt::AlignBottom);
        chart->addAxis(y, Qt::AlignLeft);

        series->attachAxis(x);
        series->attachAxis(y);

        chart->legend()->hide();

        auto* view = new QChartView(chart);

        view->setRenderHint(
            QPainter::Antialiasing
        );

        view->setMinimumHeight(275);

        view->setStyleSheet(
            "border:1px solid #334155;"
            "border-radius:10px;"
        );

        return view;
    }

    static void pushSample(
        std::deque<double>& history,
        QLineSeries* series,
        double value
    ) {
        history.push_back(value);

        while (history.size() > 60)
            history.pop_front();

        QList<QPointF> points;

        int x = 60 -
            static_cast<int>(history.size());

        for (double sample : history)
            points.append(QPointF(x++, sample));

        series->replace(points);
    }

    void refresh() {
        auto s = monitor_.snapshot();

        if (s.generation == 0 ||
            s.generation == lastGeneration_)
            return;

        lastGeneration_ = s.generation;

        if (s.cpuValid) {
            cpuValue_->setText(
                QString::number(s.cpu, 'f', 1) + "%"
            );

            pushSample(
                cpuHistory_, cpuSeries_, s.cpu
            );
        }

        if (s.memoryValid) {
            ramValue_->setText(
                QString::number(
                    s.memory, 'f', 1
                ) + "%"
            );

            pushSample(
                ramHistory_, ramSeries_, s.memory
            );

            ramDetail_->setText(
                QString("RAM: %1 GiB used / %2 GiB total")
                    .arg(s.ramUsed / 1048576.0, 0, 'f', 2)
                    .arg(s.ramTotal / 1048576.0, 0, 'f', 2)
            );
        }

        if (s.processesValid) {
            processValue_->setText(
                QString::number(s.processes)
            );

            zombieValue_->setText(
                QString::number(s.zombies)
            );

            zombieValue_->setStyleSheet(
                s.zombies > 0
                  ? "color:#EF4444;font-size:30px;font-weight:bold;"
                  : "color:#10B981;font-size:30px;font-weight:bold;"
            );

            stateValue_->setText(
                QString(
                    "Running: %1    |    "
                    "Sleeping / waiting: %2    |    "
                    "Stopped: %3    |    "
                    "Zombies: %4    |    "
                    "Other: %5"
                )
                .arg(s.running)
                .arg(s.sleeping)
                .arg(s.stopped)
                .arg(s.zombies)
                .arg(s.other)
            );

            zombieTable_->setRowCount(
                static_cast<int>(
                    s.zombieList.size()
                )
            );

            for (size_t i = 0;
                 i < s.zombieList.size();
                 ++i) {

                const auto& z = s.zombieList[i];

                zombieTable_->setItem(
                    static_cast<int>(i), 0,
                    new QTableWidgetItem(
                        QString::number(z.pid)
                    )
                );

                zombieTable_->setItem(
                    static_cast<int>(i), 1,
                    new QTableWidgetItem(
                        QString::fromStdString(z.name)
                    )
                );
            }

            if (s.zombies == 0) {
                zombieTable_->setRowCount(1);

                zombieTable_->setItem(
                    0, 0,
                    new QTableWidgetItem("—")
                );

                zombieTable_->setItem(
                    0, 1,
                    new QTableWidgetItem(
                        "No zombie processes detected"
                    )
                );
            }
        }

        updated_->setText(
            "Last updated: " +
            QDateTime::currentDateTime()
                .toString("hh:mm:ss")
        );
    }

public:
    explicit DashboardTab(
        QWidget* parent = nullptr
    ) : QWidget(parent) {

        auto* outer = new QVBoxLayout(this);

        outer->setContentsMargins(0,0,0,0);

        auto* scroll = new QScrollArea;

        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);

        scroll->setHorizontalScrollBarPolicy(
            Qt::ScrollBarAlwaysOff
        );

        auto* content = new QWidget;

        content->setMinimumHeight(680);

        scroll->setWidget(content);
        outer->addWidget(scroll);

        auto* root = new QVBoxLayout(content);

        root->setContentsMargins(20,18,20,18);
        root->setSpacing(14);

        auto* header = new QHBoxLayout;

        auto* titleArea = new QVBoxLayout;

        titleArea->addWidget(
            heading("System Dashboard", 23)
        );

        auto* subtitle = new QLabel(
            "Live Linux resource monitoring"
        );

        subtitle->setStyleSheet(
            "color:#94A3B8;"
        );

        titleArea->addWidget(subtitle);

        header->addLayout(titleArea);
        header->addStretch();

        updated_ = new QLabel(
            monitor_.started()
                ? "Starting monitoring..."
                : "Monitoring thread failed"
        );

        header->addWidget(updated_);
        root->addLayout(header);

        auto* cards = new QHBoxLayout;

        cards->addWidget(
            metricCard(
                "CPU UTILIZATION",
                cpuValue_,
                "#3B82F6"
            ), 1
        );

        cards->addWidget(
            metricCard(
                "MEMORY UTILIZATION",
                ramValue_,
                "#A78BFA"
            ), 1
        );

        cards->addWidget(
            metricCard(
                "TOTAL PROCESSES",
                processValue_,
                "#22C55E"
            ), 1
        );

        cards->addWidget(
            metricCard(
                "ZOMBIE PROCESSES",
                zombieValue_,
                "#10B981"
            ), 1
        );

        root->addLayout(cards);

        auto* charts = new QHBoxLayout;

        charts->addWidget(
            makeChart(
                "CPU history",
                "#3B82F6",
                cpuSeries_
            ), 1
        );

        charts->addWidget(
            makeChart(
                "Memory history",
                "#A78BFA",
                ramSeries_
            ), 1
        );

        root->addLayout(charts, 1);

        ramDetail_ = new QLabel("Reading RAM...");
        ramDetail_->setStyleSheet("color:#94A3B8;");

        root->addWidget(ramDetail_);

        auto* processCard = new QFrame;

        processCard->setObjectName("card");

        auto* processLayout =
            new QVBoxLayout(processCard);

        processLayout->addWidget(
            heading("Process states", 17)
        );

        stateValue_ = new QLabel(
            "Reading process table..."
        );

        stateValue_->setWordWrap(true);

        processLayout->addWidget(stateValue_);

        root->addWidget(processCard);

        auto* zombieCard = new QFrame;

        zombieCard->setObjectName("card");

        auto* zombieLayout =
            new QVBoxLayout(zombieCard);

        zombieLayout->addWidget(
            heading("Zombie process detector", 17)
        );

        zombieTable_ = new QTableWidget;

        zombieTable_->setColumnCount(2);

        zombieTable_->setHorizontalHeaderLabels(
            {"PID", "Process name"}
        );

        zombieTable_->horizontalHeader()
            ->setStretchLastSection(true);

        zombieTable_->setEditTriggers(
            QAbstractItemView::NoEditTriggers
        );

        zombieTable_->verticalHeader()->hide();

        zombieTable_->setMinimumHeight(110);

        zombieLayout->addWidget(zombieTable_);

        root->addWidget(zombieCard);

        timer_ = new QTimer(this);

        connect(
            timer_,
            &QTimer::timeout,
            this,
            [this] { refresh(); }
        );

        timer_->start(1000);

        refresh();
    }

    ~DashboardTab() override {
        if (timer_)
            timer_->stop();
    }
};
