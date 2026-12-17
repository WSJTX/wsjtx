// -*- Mode: C++ -*-
#ifndef JTTY_MACRO_SETS_HPP_
#define JTTY_MACRO_SETS_HPP_

#include <array>
#include <QString>
#include <QVector>

class QSettings;

namespace Jtty
{
  // F1-F8 and Shift+F1-F8.
  inline constexpr int macroKeyCount = 16;

  struct Macro
  {
    QString label;
    QString text;

    bool operator== (Macro const& other) const
    {
      return label == other.label && text == other.text;
    }
  };

  // What Enter does when Enter Sends Message is on: step through a contest
  // QSO (see enterSendsKey), or for Off act like the Send message button.
  enum class EnterRole { Off, Run, SearchAndPounce };

  // Each live-entry mode has its own sets, defaults and settings group: a
  // contest exchange and a CW EME exchange have little in common, and the
  // serial-number and exchange tokens mean nothing in CW.
  enum class Flavour { Jtty, Cw };

  struct MacroSet
  {
    QString name;
    // The built-in's key, whose name is fixed and whose contents can be
    // restored: "Run", "S&P" or "Chat" in JTTY, "CQ", "Answer" or "Chat" in
    // CW. Empty for a user set.
    QString builtIn;
    std::array<Macro, macroKeyCount> macros;
    EnterRole enterRole {EnterRole::Off};

    bool isBuiltIn () const { return !builtIn.isEmpty (); }
  };

  QVector<MacroSet> defaultMacroSets (Flavour flavour = Flavour::Jtty);
  MacroSet defaultMacroSet (QString const& builtIn, Flavour flavour = Flavour::Jtty);
  // The QSettings group each flavour persists under.
  QString macroSettingsGroup (Flavour flavour);

  // Keys are 1-based: 1-8 are F1-F8, 9-16 are Shift+F1-F8.
  QString macroKeyName (int key);

  // Enter Sends Message, as in N1MM: how far the QSO with the current DX
  // call has got, by which macro key was last sent to it.
  enum class EnterStep { Idle, CallSent, ExchangeSent, Done };

  // The macro key Enter sends next, or 0 for none.
  //   Run: no DX call F1 (CQ); then F2 (call + exchange); then F3 (TU, log).
  //   S&P: F4 (my call); then F2 (exchange); then F3 (TU, log).
  // CW's Answer set has its answer on F1 and "Sign off" on F4, so S&P opens
  // with F1 there.
  int enterSendsKey (EnterRole role, EnterStep step, bool haveDxCall,
                     Flavour flavour = Flavour::Jtty);
  // The step after macro key 'key' was sent, however it was sent.
  EnterStep stepAfterKey (EnterRole role, int key, EnterStep step,
                          Flavour flavour = Flavour::Jtty);
  // The key S&P opens with: the one that sends my call.
  int answerKey (Flavour flavour);

  // True if text names myCall as a word: the call itself, <CALL>, CALL/P,
  // X/CALL, with punctuation after it (CALL, CALL: ...). Case does not matter.
  bool textHasCall (QString const& text, QString const& myCall);

  // The Chat style's optional prefix: "CALL: " in front of text that does not
  // name myCall. Text is returned unchanged if it is blank, or myCall is empty.
  QString withMyCallPrefix (QString const& text, QString const& myCall);

  // Whether the text about to be committed is the first of an over and so
  // gets the prefix. `prefixedThisOver` (a slice of the streaming over already
  // got it) only counts while `streaming`: a send made while PTT is not armed
  // (Enter, Send) is an over of its own, so a flag left by an earlier F9 over
  // must not suppress it.
  bool overPrefixDue (bool prefixEnabled, bool chatStyle, int committed,
                      bool nothingPending, bool prefixedThisOver, bool streaming,
                      bool textNamesMyCall);

  class MacroLibrary
  {
  public:
    explicit MacroLibrary (Flavour flavour = Flavour::Jtty);

    Flavour flavour () const { return m_flavour; }

    QVector<MacroSet> const& sets () const { return m_sets; }
    int currentIndex () const { return m_current; }
    MacroSet const& current () const { return m_sets.at (m_current); }
    Macro macro (int key) const;

    void setCurrentIndex (int index);
    bool selectByName (QString const& name);

    void setMacro (int setIndex, int key, Macro const& macro);
    void setEnterRole (int setIndex, EnterRole role);

    // A name not already in use, made from base.
    QString uniqueName (QString const& base) const;

    // Copies setIndex under a fresh name, appended; returns the new index.
    int addUserSet (QString const& name, int copyFrom);
    // User sets only; the name must be non-empty and unused.
    bool renameSet (int index, QString const& name);
    // User sets only. The current selection stays on the same set, or falls
    // back to the first set if that one was removed.
    bool removeSet (int index);
    // Built-in sets only.
    bool restoreDefaults (int index);

    // Missing or unreadable settings give the defaults; built-in sets missing
    // from the settings are restored, so they are always present.
    void load (QSettings& settings);
    void save (QSettings& settings) const;

  private:
    Flavour m_flavour {Flavour::Jtty};
    QVector<MacroSet> m_sets;
    int m_current {0};
  };
}

#endif
