#include "MetaDataRegistry.hpp"

#include <QMetaType>
#include <QItemEditorFactory>
#include <QStandardItemEditorCreator>

#include "Radio.hpp"
#include "models/FrequencyList.hpp"
#include "Audio/AudioDevice.hpp"
#include "Audio/AudioDeviceInfo.hpp"
#include "Audio/AudioStreamDescriptor.hpp"
#include "Audio/TxAudioQueue.hpp"
#include "Audio/TxIdentity.hpp"
#include "Audio/TxPlaybackEvidence.hpp"
#include "Audio/TxRequest.hpp"
#include "Configuration.hpp"
#include "models/StationList.hpp"
#include "Transceiver/Transceiver.hpp"
#include "Transceiver/TransceiverFactory.hpp"
#include "WFPalette.hpp"
#include "models/IARURegions.hpp"
#include "models/DecodeHighlightingModel.hpp"
#include "widgets/DateTimeEdit.hpp"

namespace
{
  template<typename T>
  void register_settings_type (char const * name)
  {
#if QT_VERSION < QT_VERSION_CHECK (6, 0, 0)
    qRegisterMetaTypeStreamOperators<T> (name);
#else
    qRegisterMetaType<T> (name);
#endif
  }

  class ItemEditorFactory final
    : public QItemEditorFactory
  {
  public:
    ItemEditorFactory ()
      : default_factory_ {QItemEditorFactory::defaultFactory ()}
    {
    }

    QWidget * createEditor (int user_type, QWidget * parent) const override
    {
      auto editor = QItemEditorFactory::createEditor (user_type, parent);
      return editor ? editor : default_factory_->createEditor (user_type, parent);
    }

  private:
    QItemEditorFactory const * default_factory_;
  };
}

void register_types ()
{
  auto item_editor_factory = new ItemEditorFactory;
  QItemEditorFactory::setDefaultFactory (item_editor_factory);

  // types in Radio.hpp are registered in their own translation unit
  // as they are needed in the wsjtx_udp shared library too

  // we still have to register the fully qualified names of enum types
  // used as signal/slot connection arguments since the new Qt 5.5
  // Q_ENUM macro only seems to register the unqualified name
  
  item_editor_factory->registerEditor (qMetaTypeId<QDateTime> (), new QStandardItemEditorCreator<DateTimeEdit> ());

  // V101 Frequency list model
  register_settings_type<FrequencyList_v2_101::Item> ("Item_v2_101");
  QMetaType::registerConverter<FrequencyList_v2_101::Item, QString> (&FrequencyList_v2_101::Item::toString);
  register_settings_type<FrequencyList_v2_101::FrequencyItems> ("FrequencyItems_v2_101");
  // Qt 6 writes canonical container names; Qt 5 must also recognize them.
  register_settings_type<FrequencyList_v2_101::FrequencyItems> ("QList<FrequencyList_v2_101::Item>");

  // V100 Frequency list model
  register_settings_type<FrequencyList_v2::Item> ("Item_v2");
  register_settings_type<FrequencyList_v2::FrequencyItems> ("FrequencyItems_v2");
  register_settings_type<FrequencyList_v2::FrequencyItems> ("QList<FrequencyList_v2::Item>");

  // defunct old versions
  register_settings_type<FrequencyList::Item> ("Item");
  register_settings_type<FrequencyList::FrequencyItems> ("FrequencyItems");
  register_settings_type<FrequencyList::FrequencyItems> ("QList<FrequencyList::Item>");

  // Audio device
  qRegisterMetaType<AudioDeviceInfo> ("AudioDeviceInfo");
  qRegisterMetaType<AudioDevice::Channel> ("AudioDevice::Channel");
  qRegisterMetaType<AudioStreamDescriptor> ("AudioStreamDescriptor");
  qRegisterMetaType<TxEvidence::TxSessionId> ("TxEvidence::TxSessionId");
  qRegisterMetaType<TxEvidence::TxGeneration> ("TxEvidence::TxGeneration");
  qRegisterMetaType<TxEvidence::TxPlaybackContext> ("TxEvidence::TxPlaybackContext");
  qRegisterMetaType<TxEvidence::TxOutputError> ("TxEvidence::TxOutputError");
  qRegisterMetaType<TxAudioQueueEpoch> ("TxAudioQueueEpoch");
  qRegisterMetaType<TxAudioQueueProgress> ("TxAudioQueueProgress");
  qRegisterMetaType<TxAudioQueueDrainState> ("TxAudioQueueDrainState");
  qRegisterMetaType<TxAudioQueueEnqueueFailure> ("TxAudioQueueEnqueueFailure");
  TxEvidence::register_tx_request_type ();
  qRegisterMetaType<TxEvidence::TxStartSnapshot> ("TxEvidence::TxStartSnapshot");
  qRegisterMetaType<TxEvidence::TxRawPlayoutSnapshot> ("TxEvidence::TxRawPlayoutSnapshot");

  // Configuration
  register_settings_type<Configuration::DataMode> ("Configuration::DataMode");
  register_settings_type<Configuration::Type2MsgGen> ("Configuration::Type2MsgGen");

  // Station details
  qRegisterMetaType<StationList::Station> ("Station");
  QMetaType::registerConverter<StationList::Station, QString> (&StationList::Station::toString);
  qRegisterMetaType<StationList::Stations> ("Stations");
  register_settings_type<StationList::Station> ("Station");
  register_settings_type<StationList::Stations> ("Stations");
  register_settings_type<StationList::Stations> ("QList<StationList::Station>");

  // Transceiver
  qRegisterMetaType<Transceiver::TransceiverState> ("Transceiver::TransceiverState");

  // Transceiver factory
  register_settings_type<TransceiverFactory::DataBits> ("TransceiverFactory::DataBits");
  register_settings_type<TransceiverFactory::StopBits> ("TransceiverFactory::StopBits");
  register_settings_type<TransceiverFactory::Handshake> ("TransceiverFactory::Handshake");
  register_settings_type<TransceiverFactory::PTTMethod> ("TransceiverFactory::PTTMethod");
  register_settings_type<TransceiverFactory::TXAudioSource> ("TransceiverFactory::TXAudioSource");
  register_settings_type<TransceiverFactory::SplitMode> ("TransceiverFactory::SplitMode");

  // Waterfall palette
  register_settings_type<WFPalette::Colours> ("Colours");
  register_settings_type<WFPalette::Colours> ("QList<QColor>");

  // IARURegions
  register_settings_type<IARURegions::Region> ("IARURegions::Region");

  // DecodeHighlightingModel
  register_settings_type<DecodeHighlightingModel::HighlightInfo> ("HighlightInfo");
  QMetaType::registerConverter<DecodeHighlightingModel::HighlightInfo, QString> (&DecodeHighlightingModel::HighlightInfo::toString);
  register_settings_type<DecodeHighlightingModel::HighlightItems> ("HighlightItems");
  register_settings_type<DecodeHighlightingModel::HighlightItems> ("QList<DecodeHighlightingModel::HighlightInfo>");
}
