#include "wstemlabel.h"

#include <QShowEvent>

#include "moc_wstemlabel.cpp"
#include "util/logger.h"

const mixxx::Logger kLogger("WStemLabel");

WStemLabel::WStemLabel(QWidget* pParent)
        : WLabel(pParent),
          m_stemInfo(QString(), QColor()),
          m_stemNo(0) {
}

void WStemLabel::setup(const QDomNode& node, const SkinContext& context) {
    WLabel::setup(node, context);
    m_stemNo = context.selectInt(node, "StemNum");
    // qDebug() << "[STEMLABEL] StemNum = " << m_stemNo;

    VERIFY_OR_DEBUG_ASSERT(m_stemNo >= 1 && m_stemNo <= mixxx::kMaxSupportedStems) {
        SKIN_WARNING(node,
                context,
                QStringLiteral("StemNum is out of range. It should be between "
                               "1 and %1")
                        .arg(mixxx::kMaxSupportedStems));
        m_stemNo = qBound(1,
                m_stemNo,
                mixxx::kMaxSupportedStems); // Ensure m_stemNo is within the
                                            // valid range
    }
}

void WStemLabel::slotTrackUnloaded(TrackPointer) {
    m_stemInfo = StemInfo();
    updateLabel();
}

void WStemLabel::slotTrackLoaded(TrackPointer pTrack) {
    if (!pTrack) {
        return;
    }

    auto stemInfo = pTrack->getStemInfo();

    if (stemInfo.isEmpty()) {
        return;
    }

    VERIFY_OR_DEBUG_ASSERT(m_stemNo <= stemInfo.size()) {
        kLogger.warning() << "Stem number out of range. m_stemNo: " << m_stemNo
                          << ", stemInfo size: " << stemInfo.size();
        return;
    }

    m_stemInfo = stemInfo[m_stemNo - 1];
    updateLabel();
}

void WStemLabel::updateLabel() {
    QColor color = m_stemInfo.getColor();
    QString text = m_stemInfo.getLabel();
    // qDebug() << "[STEMLABEL] StemNum = " << m_stemNo << " label = " << text << "color" << color;
    setTextColor(color);
    setLabelText(text);
}

// void WStemLabel::setTextColor(const QColor& color) {
//     QPalette palette = this->palette();
//     palette.setColor(QPalette::WindowText, color);
//     this->setPalette(palette);
// }

void WStemLabel::setTextColor(const QColor& color) {
    // The colour is set with a stylesheet of the widget and not with a palette:
    // a palette set here is lost when the style of the widget is applied again
    // (a new page of a stack, a size change of the waveforms). The stylesheet of
    // the widget is part of the style and stays.
    if (!color.isValid()) {
        setStyleSheet(QString());
        return;
    }
    setStyleSheet(QStringLiteral("color: rgba(%1, %2, %3, %4);")
                    .arg(color.red())
                    .arg(color.green())
                    .arg(color.blue())
                    .arg(color.alpha()));
}

void WStemLabel::showEvent(QShowEvent* pEvent) {
    WLabel::showEvent(pEvent);
    // Show the text and the colour of the stem again, after the label was hidden
    // (page of a stack) or its style was applied again
    if (!m_stemInfo.getLabel().isEmpty()) {
        qDebug() << "[STEMLABEL] shown again: StemNum" << m_stemNo
                 << "text" << text() << "stem label" << m_stemInfo.getLabel();
        updateLabel();
    }
}

void WStemLabel::setLabelText(const QString& text) {
    this->setText(text);
}
