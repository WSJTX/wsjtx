#include "LiveFrequencyValidator.hpp"

#include <QLocale>
#include <QString>
#include <QComboBox>
#include <QLineEdit>

#include "widgets/Theme.hpp"
#include "models/Bands.hpp"
#include "models/FrequencyList.hpp"

#include "moc_LiveFrequencyValidator.cpp"

LiveFrequencyValidator::LiveFrequencyValidator (QComboBox * combo_box
                                                , Bands const * bands
                                                , FrequencyList_v2_101 const * frequencies
                                                , Frequency const * nominal_frequency
                                                , bool kHz_without_k
                                                , QWidget * parent)
  : QRegularExpressionValidator {
      QRegularExpression {       // frequency in MHz or band
        bands->data (QModelIndex {}).toString () // out of band string
          + QString {R"(|((\d{0,6}(\)"}    // or up to 6 digits
          + QLocale {}.decimalPoint () // (followed by decimal separator
          + R"(\d{0,2})?)([Mm]{1,2}|([Cc][Mm])))|(\d{0,6}(\)" // followed by up to 2 digits and either 'm' or 'cm' or 'mm' (case insensitive))
          + QLocale {}.decimalPoint () // or a decimal separator
          + R"(\d{0,6})?)|(\d{0,3}(\)"        //  followed by up to 6
                                              //  digits or a decimal number
          + QLocale {}.decimalPoint () // or a decimal separator
          + R"(\d{0,6})?[Kk]))"        // followed by a 'k' or 'K'
          , QRegularExpression::UseUnicodePropertiesOption
      }
      , parent
    }
  , bands_ {bands}
  , frequencies_ {frequencies}
  , nominal_frequency_ {nominal_frequency}
  , combo_box_ {combo_box}
  , kHz_without_k_ {kHz_without_k}
{
  connect (combo_box_->lineEdit (), &QLineEdit::textEdited, this,
           [this] (QString const&) {user_edited_ = true;});
}

auto LiveFrequencyValidator::validate (QString& input, int& pos) const -> State
{
  auto state = QRegularExpressionValidator::validate (input, pos);
  // by never being Acceptable we force fixup calls on ENTER or
  // losing focus
  return Acceptable == state ? Intermediate : state;
}

void LiveFrequencyValidator::fixup (QString& input) const
{
  auto const user_edited = user_edited_;
  user_edited_ = false;
  Frequency requested_frequency {0};
  bool has_requested_frequency {false};
  QRegularExpressionValidator::fixup (input);
  if (!bands_->oob ().startsWith (input))
    {
      if (input.contains ('m', Qt::CaseSensitive))
        {
          input = input.toLower ();

          QVector<QVariant> frequencies;
          for (auto const& item : *frequencies_)
            {
              if (bands_->find (item.frequency_) == input)
                {
                  frequencies << item.frequency_;
                }
            }
          if (!frequencies.isEmpty ())
            {
              requested_frequency = frequencies.first ().value<Frequency> ();
              has_requested_frequency = true;
            }
          else
            {
              input = QString {};
            }
        }
      else if ((input.contains (QChar {'k'}, Qt::CaseInsensitive)) or (kHz_without_k_ && !input.contains (QChar {'M'}, Qt::CaseSensitive)))
        {
          // kHz in current MHz input
          auto f = Radio::frequency (input.remove (QChar {'k'}, Qt::CaseInsensitive), 3);
          f += *nominal_frequency_ / 1000000u * 1000000u;
          input = bands_->find (f);
          requested_frequency = f;
          has_requested_frequency = true;
        }
      else
        {
          // frequency input
          auto f = Radio::frequency (input.remove (QChar {'M'}, Qt::CaseSensitive), 6);
          input = bands_->find (f);
          requested_frequency = f;
          has_requested_frequency = true;
        }

      Theme::setState (combo_box_, bands_->oob () == input
                       ? Theme::State::OutOfBand : Theme::State::Normal);
      combo_box_->setCurrentText (input);
      if (user_edited && has_requested_frequency) Q_EMIT valid (requested_frequency);
    }
  if (user_edited && !has_requested_frequency) Q_EMIT unresolvedSubmission ();
}
