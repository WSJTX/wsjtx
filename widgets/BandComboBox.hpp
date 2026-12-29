#ifndef BAND_COMBO_BOX_HPP__
#define BAND_COMBO_BOX_HPP__

#include <QComboBox>

class Bands;

class BandComboBox
  : public QComboBox
{
public:
  explicit BandComboBox (QWidget * = nullptr);
  void updateMinimumWidth (Bands const&);

private:
  void showPopup () override;
};

#endif
