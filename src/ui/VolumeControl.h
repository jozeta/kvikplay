#pragma once

#include <QWidget>
#include <QSlider>
#include <QPushButton>
#include <QLabel>
#include <QTimer>

namespace kvikplay {

class VolumeControl : public QWidget {
    Q_OBJECT

public:
    explicit VolumeControl(QWidget* parent = nullptr);

    void setVolume(int percent);
    int volume() const { return m_volume; }

    static constexpr int kMaxVolume = 150;
    // Above 100 %: mpv amplifies, and the slider and percentage show it in a warning colour.
    bool isBoosted() const { return m_volume > 100; }

    void setMuted(bool muted);
    bool isMuted() const { return m_isMuted; }

    // The volume slider is being dragged.
    bool isSliderDown() const { return m_slider->isSliderDown(); }

signals:
    void volumeChanged(int percent);
    void muteToggled();

protected:
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;

private:
    void updateIcon();
    void updateBoostStyle();
    void showSlider();
    void hideSlider();

    QPushButton* m_iconButton{nullptr};
    QWidget* m_sliderContainer{nullptr};
    QSlider* m_slider{nullptr};
    QLabel* m_percentLabel{nullptr};

    QTimer* m_sliderHideTimer{nullptr};

    int m_volume{100};
    bool m_styledBoosted{false};
    bool m_isMuted{false};
};

} // namespace kvikplay
