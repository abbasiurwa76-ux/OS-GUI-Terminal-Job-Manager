// Owner: Farooq, 242751
#pragma once
#include "../common/ipc.hpp"
#include <QByteArray>
#include <QDateTime>
#include <QFont>
#include <QFontDatabase>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QList>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyle>
#include <QTableView>
#include <QTextCursor>
#include <QTextDocument>
#include <QWidget>
#include <QColor>
#include <QBrush>
#include <QStringList>
#include <QItemSelectionModel>

inline QString decoded(const QByteArray& b){return QString::fromStdString(ipc::decode(b.toStdString()));}
inline QString raw(const QByteArray& b){return QString::fromUtf8(b);}
inline QString epochText(const QByteArray& b){
    bool ok=false;qlonglong t=b.toLongLong(&ok);
    return ok&&t>0?QDateTime::fromSecsSinceEpoch(t).toString("yyyy-MM-dd hh:mm:ss"):"—";
}
inline QFont monoFont(){
    auto families=QFontDatabase::families();
    for(const QString& f:{QString("JetBrains Mono"),QString("Fira Code"),QString("DejaVu Sans Mono")})
        if(families.contains(f)){QFont font(f,10);font.setStyleHint(QFont::Monospace);return font;}
    QFont f=QFontDatabase::systemFont(QFontDatabase::FixedFont);f.setPointSize(10);return f;
}
inline QLabel* sectionLabel(const QString& text,const char* module,QWidget* parent=nullptr){
    auto* l=new QLabel(text,parent);l->setProperty("module",module);l->setObjectName("sectionTitle");return l;
}
inline QLabel* muted(const QString& text,QWidget* p=nullptr){
    auto* l=new QLabel(text,p);l->setObjectName("muted");return l;
}
inline QPushButton* button(const QString& text,QStyle::StandardPixmap icon,QWidget* p=nullptr,
                           const char* accent=nullptr){
    auto* b=new QPushButton(text,p);
    b->setIcon(b->style()->standardIcon(icon));
    if(accent)b->setProperty("accent",accent);
    return b;
}
inline void tableSetup(QTableView* t,QStandardItemModel* m,int stretch){
    t->setModel(m);t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setAlternatingRowColors(true);t->setShowGrid(false);
    t->verticalHeader()->setVisible(false);t->verticalHeader()->setDefaultSectionSize(34);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    if(stretch>=0)t->horizontalHeader()->setSectionResizeMode(stretch,QHeaderView::Stretch);
}
inline QList<QStandardItem*> items(const QStringList& values){
    QList<QStandardItem*> row;
    for(const auto& v:values){auto* item=new QStandardItem(v);item->setEditable(false);row<<item;}
    return row;
}
inline void badge(QStandardItem* item,const QString& state){
    QColor color("#94A3B8"),bg("#26354B");
    if(state=="Running"||state=="Enabled"||state=="Success"||state=="Met"){
        color=QColor("#86EFAC");bg=QColor("#153C35");
    }else if(state=="Stopped"||state=="Queued"||state=="Pending"||state=="Disabled"){
        color=QColor("#FBBF24");bg=QColor("#433625");
    }else if(state=="Killed"||state=="Failed"||state=="Missed"){
        color=QColor("#FCA5A5");bg=QColor("#492F3B");
    }
    item->setForeground(QBrush(color));item->setBackground(QBrush(bg));
}
inline QString selectedKey(QTableView* table,QStandardItemModel* model){
    auto r=table->selectionModel()->selectedRows();
    return r.isEmpty()?QString():model->index(r.first().row(),0).data().toString();
}
inline void restoreSelection(QTableView* table,QStandardItemModel* model,const QString& key){
    for(int i=0;i<model->rowCount();++i)
        if(model->index(i,0).data().toString()==key){table->selectRow(i);return;}
}
inline void appendPlain(QPlainTextEdit* log,const QString& text){
    auto c=log->textCursor();c.movePosition(QTextCursor::End);c.insertText(text);
    log->setTextCursor(c);log->ensureCursorVisible();
}
inline QList<QByteArray> takeLines(QByteArray& buffer,const QByteArray& incoming){
    buffer+=incoming;QList<QByteArray> lines;
    qsizetype i;
    while((i=buffer.indexOf('\n'))>=0){
        QByteArray line=buffer.left(i);buffer.remove(0,i+1);
        if(line.endsWith('\r'))line.chop(1);
        lines<<line;
    }
    if(buffer.size()>1024*1024)buffer.clear();
    return lines;
}
