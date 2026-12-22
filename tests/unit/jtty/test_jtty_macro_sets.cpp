#include <QtTest>

#include <QSettings>
#include <QTemporaryDir>

#include "widgets/JttyMacroSets.hpp"
#include "widgets/JttyMessages.hpp"
#include "widgets/JttyTransmitText.hpp"

class TestJttyMacroSets final
  : public QObject
{
  Q_OBJECT

  QTemporaryDir m_dir;

  QString settingsPath (QString const& name) const
  {
    return m_dir.filePath (name + QStringLiteral (".ini"));
  }

private slots:

  void builtInSetsComeFirstInOrder ()
  {
    Jtty::MacroLibrary const library;
    QCOMPARE (library.sets ().size (), 3);
    QCOMPARE (library.sets ()[0].name, QStringLiteral ("Run"));
    QCOMPARE (library.sets ()[1].name, QStringLiteral ("S&P"));
    QCOMPARE (library.sets ()[2].name, QStringLiteral ("Chat"));
    for (auto const& set : library.sets ()) QVERIFY (set.isBuiltIn ());
    QCOMPARE (library.currentIndex (), 0);
  }

  void runSetIsTheNativeFormsWrappedInPtt ()
  {
    auto const run = Jtty::defaultMacroSet (QStringLiteral ("Run"));
    for (int key = 1; key <= 8; ++key) {
      auto const control = Jtty::parseMacroControl (run.macros[key - 1].text);
      QCOMPARE (control.text, Jtty::nativeMacroTemplate (key));
      QVERIFY (control.pttOn);
      QVERIFY (control.pttOff);
      QCOMPARE (control.logQso, key == 3 || key == 6);
      QCOMPARE (control.startsNextQso (), key == 6);
      QVERIFY (!run.macros[key - 1].label.isEmpty ());
    }
    for (int key = 9; key <= Jtty::macroKeyCount; ++key) {
      QVERIFY (run.macros[key - 1].text.isEmpty ());
    }
  }

  void chatOpenerLeavesPttOn ()
  {
    auto const chat = Jtty::defaultMacroSet (QStringLiteral ("Chat"));
    auto const open = Jtty::parseMacroControl (chat.macros[1].text);
    QVERIFY (open.pttOn);
    QVERIFY (!open.pttOff);
    auto const over = Jtty::parseMacroControl (chat.macros[2].text);
    QVERIFY (!over.pttOn);
    QVERIFY (over.pttOff);
  }

  void chatHasCqGridAndLeavesTheRestForTheOperator ()
  {
    auto const chat = Jtty::defaultMacroSet (QStringLiteral ("Chat"));
    QCOMPARE (chat.macros[0].text, QStringLiteral ("%[CQ CQ CQ DE %M %M K%]"));
    QCOMPARE (chat.macros[4].label, QStringLiteral ("CQ grid"));
    auto const cq = Jtty::parseMacroControl (chat.macros[4].text);
    QCOMPARE (cq.text, QStringLiteral ("CQ %M %G"));
    QVERIFY (cq.pttOn);
    QVERIFY (cq.pttOff);
    // F6 and the keys after it are blank: a default set does not spend a key
    // on a test string; the operator puts their own text there.
    for (int key = 6; key <= Jtty::macroKeyCount; ++key) {
      QVERIFY (chat.macros[key - 1].text.isEmpty ());
    }
    // Run and S&P have no CQ-with-grid macro to find.
    for (QString const& name : {QStringLiteral ("Run"), QStringLiteral ("S&P")}) {
      auto const set = Jtty::defaultMacroSet (name);
      for (int key = 9; key <= Jtty::macroKeyCount; ++key) {
        QVERIFY (set.macros[key - 1].text.isEmpty ());
      }
    }
  }

  void selectingASetByButtonName ()
  {
    // What the style buttons do: each names its set, and the library follows.
    Jtty::MacroLibrary library;
    QVERIFY (library.selectByName (QStringLiteral ("Chat")));
    QCOMPARE (library.current ().name, QStringLiteral ("Chat"));
    QVERIFY (library.selectByName (QStringLiteral ("S&P")));
    QCOMPARE (library.currentIndex (), 1);
    QVERIFY (library.selectByName (QStringLiteral ("Run")));
    QCOMPARE (library.currentIndex (), 0);
    QVERIFY (!library.selectByName (QStringLiteral ("No such set")));
    QCOMPARE (library.currentIndex (), 0);
  }

  void myCallPrefixIsAddedOnlyWhenTheCallIsMissing ()
  {
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("HELLO JOE"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("DL3WDG: HELLO JOE"));
    // Any case, any form that names the station.
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("hello joe de dl3wdg"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("hello joe de dl3wdg"));
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("K1JT DE <DL3WDG> K"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("K1JT DE <DL3WDG> K"));
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("TNX DL3WDG."), QStringLiteral ("DL3WDG")),
              QStringLiteral ("TNX DL3WDG."));
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("DL3WDG: HELLO"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("DL3WDG: HELLO"));
    // Portable forms count as the station, on either side.
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("HELLO DL3WDG/P"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("HELLO DL3WDG/P"));
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("HELLO DL3WDG"), QStringLiteral ("DL3WDG/P")),
              QStringLiteral ("HELLO DL3WDG"));
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("HELLO EA8/DL3WDG"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("HELLO EA8/DL3WDG"));
    // A longer call that merely contains it is another station.
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("HELLO DL3WDGX"), QStringLiteral ("DL3WDG")),
              QStringLiteral ("DL3WDG: HELLO DL3WDGX"));
    // The prefix carries the call as set, in capitals; spacing is tidied.
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("  HI "), QStringLiteral (" dl3wdg/p ")),
              QStringLiteral ("DL3WDG/P: HI"));
    // Nothing to do without a call or without text.
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("HELLO"), QString {}), QStringLiteral ("HELLO"));
    QCOMPARE (Jtty::withMyCallPrefix (QStringLiteral ("  "), QStringLiteral ("DL3WDG")),
              QStringLiteral ("  "));
    QVERIFY (!Jtty::textHasCall (QStringLiteral ("DL3WDG"), QString {}));
  }

  void everyOverGetsThePrefixOnce ()
  {
    // overPrefixDue (enabled, chat, committed, nothingPending, prefixedThisOver,
    //                streaming, textNamesMyCall)
    // The first text of a streaming over gets it ...
    QVERIFY (Jtty::overPrefixDue (true, true, 0, true, false, true, false));
    // ... but not a later slice of the same over.
    QVERIFY (!Jtty::overPrefixDue (true, true, 0, true, true, true, false));
    // A send made while PTT is not armed (Enter, Send) is an over of its own,
    // even when an earlier F9 over left its flag set.
    QVERIFY (Jtty::overPrefixDue (true, true, 0, true, true, false, false));
    // Every Enter send in turn, with the box cleared between them.
    QVERIFY (Jtty::overPrefixDue (true, true, 0, true, false, false, false));
    QVERIFY (Jtty::overPrefixDue (true, true, 0, true, false, false, false));
    // The other conditions still hold.
    QVERIFY (!Jtty::overPrefixDue (false, true, 0, true, false, false, false)); // box off
    QVERIFY (!Jtty::overPrefixDue (true, false, 0, true, false, false, false)); // Run / S&P
    QVERIFY (!Jtty::overPrefixDue (true, true, 12, true, false, false, false)); // text already sent
    QVERIFY (!Jtty::overPrefixDue (true, true, 0, false, false, false, false)); // text pending
    QVERIFY (!Jtty::overPrefixDue (true, true, 0, true, false, false, true));   // names my call
  }

  void enterRolesOfTheBuiltInSets ()
  {
    QCOMPARE (Jtty::defaultMacroSet (QStringLiteral ("Run")).enterRole, Jtty::EnterRole::Run);
    QCOMPARE (Jtty::defaultMacroSet (QStringLiteral ("S&P")).enterRole,
              Jtty::EnterRole::SearchAndPounce);
    QCOMPARE (Jtty::defaultMacroSet (QStringLiteral ("Chat")).enterRole, Jtty::EnterRole::Off);
    // Logging only at F3 (TU) and, in Run, F6 (TU NOW, which opens the next QSO).
    for (QString const& name : {QStringLiteral ("Run"), QStringLiteral ("S&P")}) {
      auto const set = Jtty::defaultMacroSet (name);
      bool const run = name == QStringLiteral ("Run");
      for (int key = 1; key <= Jtty::macroKeyCount; ++key) {
        QCOMPARE (Jtty::parseMacroControl (set.macros[key - 1].text).logQso,
                  key == 3 || (run && key == 6));
      }
    }
  }

  // Each step: what Enter sends, then the step that follows.
  void runEnterSequence ()
  {
    using Jtty::EnterStep;
    auto const run = Jtty::EnterRole::Run;
    QCOMPARE (Jtty::enterSendsKey (run, EnterStep::Idle, false), 1);
    QCOMPARE (Jtty::stepAfterKey (run, 1, EnterStep::Idle), EnterStep::Idle);
    QCOMPARE (Jtty::enterSendsKey (run, EnterStep::Idle, true), 2);
    QCOMPARE (Jtty::stepAfterKey (run, 2, EnterStep::Idle), EnterStep::ExchangeSent);
    QCOMPARE (Jtty::enterSendsKey (run, EnterStep::ExchangeSent, true), 3);
    QCOMPARE (Jtty::stepAfterKey (run, 3, EnterStep::ExchangeSent), EnterStep::Done);
    // DX Call not cleared after logging: back to CQ.
    QCOMPARE (Jtty::enterSendsKey (run, EnterStep::Done, true), 1);
    // AGN? and the like leave the step alone.
    QCOMPARE (Jtty::stepAfterKey (run, 7, EnterStep::ExchangeSent), EnterStep::ExchangeSent);
    QCOMPARE (Jtty::stepAfterKey (run, 4, EnterStep::ExchangeSent), EnterStep::ExchangeSent);
  }

  void searchAndPounceEnterSequence ()
  {
    using Jtty::EnterStep;
    auto const sp = Jtty::EnterRole::SearchAndPounce;
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::Idle, false), 0);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::Idle, true), 4);
    QCOMPARE (Jtty::stepAfterKey (sp, 4, EnterStep::Idle), EnterStep::CallSent);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::CallSent, true), 2);
    QCOMPARE (Jtty::stepAfterKey (sp, 2, EnterStep::CallSent), EnterStep::ExchangeSent);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::ExchangeSent, true), 3);
    QCOMPARE (Jtty::stepAfterKey (sp, 3, EnterStep::ExchangeSent), EnterStep::Done);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::Done, true), 0);
    QCOMPARE (Jtty::stepAfterKey (sp, 1, EnterStep::CallSent), EnterStep::CallSent);
  }

  // CW's Answer set answers on F1; its F4 is "Sign off", which must never be
  // the first thing Enter sends.
  void cwAnswerEnterSequence ()
  {
    using Jtty::EnterStep;
    auto const cw = Jtty::Flavour::Cw;
    auto const answer = Jtty::defaultMacroSet (QStringLiteral ("Answer"), cw);
    QCOMPARE (answer.enterRole, Jtty::EnterRole::SearchAndPounce);
    auto const sp = answer.enterRole;
    int const first = Jtty::enterSendsKey (sp, EnterStep::Idle, true, cw);
    QCOMPARE (first, 1);
    QCOMPARE (answer.macros[first - 1].label, QStringLiteral ("Answer"));
    QCOMPARE (Jtty::stepAfterKey (sp, 1, EnterStep::Idle, cw), EnterStep::CallSent);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::CallSent, true, cw), 2);
    QCOMPARE (Jtty::stepAfterKey (sp, 2, EnterStep::CallSent, cw), EnterStep::ExchangeSent);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::ExchangeSent, true, cw), 3);
    QCOMPARE (Jtty::stepAfterKey (sp, 3, EnterStep::ExchangeSent, cw), EnterStep::Done);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::Done, true, cw), 0);
    QCOMPARE (Jtty::stepAfterKey (sp, 4, EnterStep::CallSent, cw), EnterStep::CallSent);
    QCOMPARE (Jtty::enterSendsKey (sp, EnterStep::Idle, false, cw), 0);
  }

  void enterOffSendsNothing ()
  {
    using Jtty::EnterStep;
    auto const off = Jtty::EnterRole::Off;
    for (bool haveCall : {false, true}) {
      QCOMPARE (Jtty::enterSendsKey (off, EnterStep::Idle, haveCall), 0);
    }
    QCOMPARE (Jtty::stepAfterKey (off, 2, EnterStep::Idle), EnterStep::Idle);
  }

  void enterRoleIsCopiedSavedAndRestored ()
  {
    Jtty::MacroLibrary library;
    int const user = library.addUserSet (QStringLiteral ("Sprint"), 1);
    QCOMPARE (library.sets ()[user].enterRole, Jtty::EnterRole::SearchAndPounce);
    library.setEnterRole (user, Jtty::EnterRole::Run);
    library.setEnterRole (0, Jtty::EnterRole::Off);
    {
      QSettings settings {settingsPath (QStringLiteral ("enter")), QSettings::IniFormat};
      library.save (settings);
    }
    QSettings settings {settingsPath (QStringLiteral ("enter")), QSettings::IniFormat};
    Jtty::MacroLibrary loaded;
    loaded.load (settings);
    QCOMPARE (loaded.sets ()[0].enterRole, Jtty::EnterRole::Off);
    QCOMPARE (loaded.sets ()[user].enterRole, Jtty::EnterRole::Run);
    QVERIFY (loaded.restoreDefaults (0));
    QCOMPARE (loaded.sets ()[0].enterRole, Jtty::EnterRole::Run);
  }

  void keyNames ()
  {
    QCOMPARE (Jtty::macroKeyName (1), QStringLiteral ("F1"));
    QCOMPARE (Jtty::macroKeyName (8), QStringLiteral ("F8"));
    QCOMPARE (Jtty::macroKeyName (9), QStringLiteral ("Shift+F1"));
    QCOMPARE (Jtty::macroKeyName (16), QStringLiteral ("Shift+F8"));
    QVERIFY (Jtty::macroKeyName (0).isEmpty ());
    QVERIFY (Jtty::macroKeyName (17).isEmpty ());
  }

  void builtInSetsCannotBeRenamedOrRemoved ()
  {
    Jtty::MacroLibrary library;
    QVERIFY (!library.renameSet (0, QStringLiteral ("Mine")));
    QVERIFY (!library.removeSet (1));
    QCOMPARE (library.sets ().size (), 3);
  }

  void userSetsCopyRenameAndRemove ()
  {
    Jtty::MacroLibrary library;
    int const index = library.addUserSet (QStringLiteral ("Sprint"), 0);
    QCOMPARE (index, 3);
    auto const& added = library.sets ()[index];
    QVERIFY (!added.isBuiltIn ());
    QCOMPARE (added.name, QStringLiteral ("Sprint"));
    QVERIFY (added.macros == library.sets ()[0].macros);

    QCOMPARE (library.uniqueName (QStringLiteral ("sprint")), QStringLiteral ("sprint 2"));
    QCOMPARE (library.sets ()[library.addUserSet (QStringLiteral ("Sprint"), 0)].name,
              QStringLiteral ("Sprint 2"));

    QVERIFY (!library.renameSet (index, QStringLiteral ("run")));   // case-insensitive clash
    QVERIFY (!library.renameSet (index, QStringLiteral ("   ")));
    QVERIFY (library.renameSet (index, QStringLiteral ("  NA  Sprint ")));
    QCOMPARE (library.sets ()[index].name, QStringLiteral ("NA Sprint"));

    library.setCurrentIndex (4);
    QVERIFY (library.removeSet (index));
    QCOMPARE (library.current ().name, QStringLiteral ("Sprint 2"));
    QVERIFY (library.removeSet (library.currentIndex ()));
    QCOMPARE (library.currentIndex (), 0);
  }

  void restoreDefaultsOnlyForBuiltIns ()
  {
    Jtty::MacroLibrary library;
    library.setMacro (0, 1, {QStringLiteral ("X"), QStringLiteral ("TEST")});
    QVERIFY (library.restoreDefaults (0));
    QVERIFY (library.sets ()[0].macros == Jtty::defaultMacroSet (QStringLiteral ("Run")).macros);
    int const user = library.addUserSet (QStringLiteral ("Mine"), 0);
    QVERIFY (!library.restoreDefaults (user));
  }

  void saveAndLoadRoundTrip ()
  {
    Jtty::MacroLibrary library;
    library.setMacro (0, 9, {QStringLiteral ("QRL?"), QStringLiteral ("%[QRL?%]")});
    int const user = library.addUserSet (QStringLiteral ("Sprint"), 2);
    library.setMacro (user, 16, {QStringLiteral ("Last"), QStringLiteral ("%H 73%]")});
    library.setCurrentIndex (user);
    {
      QSettings settings {settingsPath (QStringLiteral ("roundtrip")), QSettings::IniFormat};
      library.save (settings);
    }
    QSettings settings {settingsPath (QStringLiteral ("roundtrip")), QSettings::IniFormat};
    Jtty::MacroLibrary loaded;
    loaded.load (settings);
    QCOMPARE (loaded.sets ().size (), 4);
    QCOMPARE (loaded.current ().name, QStringLiteral ("Sprint"));
    for (int i = 0; i < 4; ++i) {
      QCOMPARE (loaded.sets ()[i].name, library.sets ()[i].name);
      QCOMPARE (loaded.sets ()[i].builtIn, library.sets ()[i].builtIn);
      QVERIFY (loaded.sets ()[i].macros == library.sets ()[i].macros);
    }
  }

  void loadWithNothingSavedGivesDefaults ()
  {
    QSettings settings {settingsPath (QStringLiteral ("empty")), QSettings::IniFormat};
    Jtty::MacroLibrary library;
    library.addUserSet (QStringLiteral ("Stale"), 0);
    library.load (settings);
    QCOMPARE (library.sets ().size (), 3);
    QVERIFY (library.sets ()[0].macros == Jtty::defaultMacroSet (QStringLiteral ("Run")).macros);
    QCOMPARE (library.currentIndex (), 0);
  }

  void cwDefaultsCarryTheirMacros ()
  {
    Jtty::MacroLibrary cw {Jtty::Flavour::Cw};
    // CQ: a whole over, keying and unkeying itself.
    QCOMPARE (cw.sets ().at (0).macros[0].label, QStringLiteral ("CQ"));
    QCOMPARE (cw.sets ().at (0).macros[0].text,
              QStringLiteral ("%[CQ CQ CQ DE %M %M %M K%] "));
    // Openers leave the over running, so they end in a space to finish the
    // word and let typing continue.
    QVERIFY (cw.sets ().at (0).macros[1].text.endsWith (QLatin1Char (' ')));
    QVERIFY (cw.sets ().at (1).macros[0].text.endsWith (QLatin1Char (' ')));
    // Chat's pieces append; only the last two end the over.
    auto const& chat = cw.sets ().at (2);
    QCOMPARE (chat.macros[5].text, QStringLiteral ("%R "));
    QVERIFY (!chat.macros[0].text.contains (QStringLiteral ("%]")));
    QVERIFY (chat.macros[7].text.endsWith (QStringLiteral ("%]")));
    QVERIFY (chat.macros[8].text.endsWith (QStringLiteral ("%]")));
    // JTTY's are untouched by any of this.
    Jtty::MacroLibrary jtty;
    QCOMPARE (jtty.sets ().at (0).macros[0].text, QStringLiteral ("%[CQ %M CQ%]"));
  }

  void cwAndJttySetsAreIndependent ()
  {
    QString const path = settingsPath (QStringLiteral ("perMode"));
    {
      QSettings settings {path, QSettings::IniFormat};
      Jtty::MacroLibrary jtty;
      Jtty::MacroLibrary cw {Jtty::Flavour::Cw};
      // Built-ins differ by flavour, in name and in Enter role.
      QCOMPARE (jtty.sets ().at (0).name, QStringLiteral ("Run"));
      QCOMPARE (cw.sets ().at (0).name, QStringLiteral ("CQ"));
      QCOMPARE (cw.sets ().at (1).name, QStringLiteral ("Answer"));
      QCOMPARE (cw.sets ().at (2).name, QStringLiteral ("Chat"));
      QCOMPARE (int (cw.sets ().at (0).enterRole), int (Jtty::EnterRole::Run));
      QCOMPARE (int (cw.sets ().at (1).enterRole), int (Jtty::EnterRole::SearchAndPounce));
      QCOMPARE (int (cw.sets ().at (2).enterRole), int (Jtty::EnterRole::Off));
      // CW's defaults are its own, not JTTY's.
      QVERIFY (cw.sets ().at (0).macros[0].text.contains (QStringLiteral ("CQ CQ CQ")));
      jtty.setMacro (0, 1, {QStringLiteral ("J"), QStringLiteral ("%[JTTY%]")});
      cw.setMacro (0, 1, {QStringLiteral ("C"), QStringLiteral ("%[CW%]")});
      jtty.save (settings);
      cw.save (settings);
    }
    {
      QSettings settings {path, QSettings::IniFormat};
      // Each reads back its own, from its own group.
      Jtty::MacroLibrary jtty;
      Jtty::MacroLibrary cw {Jtty::Flavour::Cw};
      jtty.load (settings);
      cw.load (settings);
      QCOMPARE (jtty.macro (1).text, QStringLiteral ("%[JTTY%]"));
      QCOMPARE (cw.macro (1).text, QStringLiteral ("%[CW%]"));
      QCOMPARE (jtty.sets ().at (0).name, QStringLiteral ("Run"));
      QCOMPARE (cw.sets ().at (0).name, QStringLiteral ("CQ"));
    }
    {
      // The groups are distinct, so an existing JTTY profile is untouched by
      // CW's arrival.
      QSettings settings {path, QSettings::IniFormat};
      QVERIFY (settings.childGroups ().contains (QStringLiteral ("JttyMacroSets")));
      QVERIFY (settings.childGroups ().contains (QStringLiteral ("CwMacroSets")));
    }
  }

  void loadRestoresMissingBuiltInsAndDropsBadEntries ()
  {
    QString const path = settingsPath (QStringLiteral ("partial"));
    {
      QSettings settings {path, QSettings::IniFormat};
      settings.beginGroup (QStringLiteral ("JttyMacroSets"));
      settings.beginWriteArray (QStringLiteral ("Sets"), 4);
      settings.setArrayIndex (0);
      settings.setValue (QStringLiteral ("Name"), QStringLiteral ("Mine"));
      settings.setValue (QStringLiteral ("Text1"), QStringLiteral ("%[CQ TEST %M%]"));
      settings.setArrayIndex (1);
      settings.setValue (QStringLiteral ("Name"), QStringLiteral ("Bogus"));
      settings.setValue (QStringLiteral ("BuiltIn"), QStringLiteral ("NoSuchSet"));
      settings.setArrayIndex (2);
      settings.setValue (QStringLiteral ("Name"), QString {});
      settings.setArrayIndex (3);
      settings.setValue (QStringLiteral ("Name"), QStringLiteral ("mine"));
      settings.endArray ();
      settings.setValue (QStringLiteral ("Current"), QStringLiteral ("Gone"));
      settings.endGroup ();
    }
    QSettings settings {path, QSettings::IniFormat};
    Jtty::MacroLibrary library;
    library.load (settings);
    QCOMPARE (library.sets ().size (), 4);
    QCOMPARE (library.sets ()[0].name, QStringLiteral ("Run"));
    QCOMPARE (library.sets ()[3].name, QStringLiteral ("Mine"));
    QCOMPARE (library.sets ()[3].macros[0].text, QStringLiteral ("%[CQ TEST %M%]"));
    QCOMPARE (library.currentIndex (), 0);
  }

  // F-keys send their expanded text through the Tx box rather than as native
  // atoms. Sent whole, the Run set must cost no more frames than those atoms.
  void runSetAsTextCostsNoMoreFramesThanNativeForms ()
  {
    struct Profile { Jtty::NativeExchangeProfile profile; QString exchange; };
    Profile const profiles[] {
      {Jtty::NativeExchangeProfile::None, {}},
      {Jtty::NativeExchangeProfile::RttyRoundup, QStringLiteral ("MA")},
      {Jtty::NativeExchangeProfile::FieldDay, QStringLiteral ("1A EMA")},
    };
    auto const run = Jtty::defaultMacroSet (QStringLiteral ("Run"));
    for (auto const& p : profiles) {
      auto const context = Jtty::nativeMacroContext (
        QStringLiteral ("K1ABC"), QStringLiteral ("W9XYZ"), 107, QStringLiteral ("FN42"), -7,
        p.profile, p.exchange);
      for (int key = 1; key <= 8; ++key) {
        auto const compiled = Jtty::compileNativeMacro (Jtty::nativeMacroTemplate (key), context);
        QVERIFY (compiled.isNative ());
        int const nativeFrames =
          Jtty::encodeNativeAtoms (compiled.atoms).tones.size () / Jtty::transmitFrameSymbols;

        auto const control = Jtty::parseMacroControl (run.macros[key - 1].text);
        auto const text = Jtty::expandLiteralMacro (control.text, context);
        auto const encoded = Jtty::encodeTransmitText (text, p.profile, true);
        QCOMPARE (encoded.status, Jtty::TransmitTextStatus::Encoded);
        int textFrames = 0;
        for (auto const& segment : encoded.segments) {
          textFrames += segment.transmit.tones.size () / Jtty::transmitFrameSymbols;
        }
        QVERIFY2 (textFrames <= nativeFrames,
                  qPrintable (QStringLiteral ("F%1 [%2]: %3 frames as text, %4 native")
                              .arg (key).arg (text).arg (textFrames).arg (nativeFrames)));
      }
    }
  }

  void everyDefaultMacroEncodes ()
  {
    auto const context = Jtty::nativeMacroContext (
      QStringLiteral ("K1ABC"), QStringLiteral ("W9XYZ"), 107, QStringLiteral ("FN42"), -7,
      Jtty::NativeExchangeProfile::None, {});
    for (auto const& set : Jtty::defaultMacroSets ()) {
      for (auto const& macro : set.macros) {
        if (macro.text.isEmpty ()) continue;
        auto const text = Jtty::expandLiteralMacro (Jtty::parseMacroControl (macro.text).text, context);
        QVERIFY2 (Jtty::encodeTransmitText (text, Jtty::NativeExchangeProfile::None, true).status
                  == Jtty::TransmitTextStatus::Encoded,
                  qPrintable (set.name + QStringLiteral (": ") + text));
      }
    }
  }
};

QTEST_GUILESS_MAIN (TestJttyMacroSets)
#include "test_jtty_macro_sets.moc"
