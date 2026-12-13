! SPDX-License-Identifier: GPL-3.0-or-later
program test_streaming_control
  use streaming_control, only: parse_control_frame, configure_fields,       &
       control_type_error, CTRL_UNKNOWN, CTRL_CONFIGURE, CTRL_HALT,         &
       CTRL_PARSE_ERR, CTRL_DISCONTINUITY, CTRL_PACK, CTRL_RENDER, CTRL_FLUSH, &
       MODE_JTTY, MODE_WSPR, encode_request, parse_encode_request, parse_render_request, &
       slot_request, parse_slot_request, &
       REF_SPECTRUM_OFF, REF_SPECTRUM_MEASURE, REF_SPECTRUM_APPLY
  implicit none

  integer :: nfail = 0
  character(len=12) :: code
  character(len=:), allocatable :: long_text
  ! JSON's white space besides the space (RFC 8259 section 2).
  character(len=*), parameter :: TB = achar(9), LF = achar(10), CR = achar(13)

  call expect_action('{"t":"discontinuity"}', CTRL_DISCONTINUITY)
  call expect_action('{"t":"halt"}', CTRL_HALT)
  call expect_action('{"t":"flush"}', CTRL_FLUSH)
  call expect_action('{"t":"configure","rxfreq":1500}', CTRL_CONFIGURE)
  call expect_action('{"t":"a_future_control"}', CTRL_UNKNOWN)
  call expect_action('{"t":"discontinuities"}', CTRL_UNKNOWN)
  call expect_action('{"t":"discontinuit"}', CTRL_UNKNOWN)
  call expect_action('{"x":"discontinuity"}', CTRL_PARSE_ERR)

  ! JTTY is selected by its name only, and only by "mode".
  call expect_mode('{"t":"configure","mode":"JTTY"}', .true., MODE_JTTY)
  call expect_mode('{"t":"configure","mode":"jtty"}', .true., MODE_JTTY)
  call expect_mode('{"t":"configure","mode":"FT8"}', .true., 8)
  write(code, '(i0)') MODE_JTTY
  call expect_mode('{"t":"configure","mode":' // trim(code) // '}', .false., 0)
  ! WSPR too: by name, case aside, and not by its number.
  call expect_mode('{"t":"configure","mode":"WSPR"}', .true., MODE_WSPR)
  call expect_mode('{"t":"configure","mode":"wspr"}', .true., MODE_WSPR)
  write(code, '(i0)') MODE_WSPR
  call expect_mode('{"t":"configure","mode":' // trim(code) // '}', .false., 0)

  ! String values decode JSON escapes to UTF-8 (RFC 8259 section 7, RFC 3629).
  call expect_call('{"t":"configure","mycall":"K1\/ABC"}', 'K1/ABC')
  call expect_call('{"t":"configure","mycall":"AB\\","mygrid":"EM18"}', 'AB\', 'EM18')
  call expect_call('{"t":"configure","mycall":"A\"B","mygrid":"EM18"}', 'A"B', 'EM18')
  call expect_call('{"t":"configure","mycall":"\b\f\n\r\t"}',                 &
       achar(8) // achar(12) // achar(10) // achar(13) // achar(9))
  call expect_call('{"t":"configure","mycall":"\u004B1ABC"}', 'K1ABC')
  call expect_call('{"t":"configure","mycall":"\u00e9"}', char(195) // char(169))
  call expect_call('{"t":"configure","mycall":"\u20AC"}',                     &
       char(226) // char(130) // char(172))
  call expect_call('{"t":"configure","mycall":"\ud83d\ude00"}',               &
       char(240) // char(159) // char(152) // char(128))
  call expect_call('{"t":"configure","mycall":"\uD83D\uDE00"}',               &
       char(240) // char(159) // char(152) // char(128))
  call expect_call('{"t":"configure","mycall":"A\u0000B"}', 'A' // achar(0) // 'B')
  ! The bounds of each UTF-8 length and of the surrogates, and every hex digit case.
  call expect_call('{"t":"configure","mycall":"\u0080"}', char(194) // char(128))
  call expect_call('{"t":"configure","mycall":"\u07ff"}', char(223) // char(191))
  call expect_call('{"t":"configure","mycall":"\u0800"}', char(224) // char(160) // char(128))
  call expect_call('{"t":"configure","mycall":"\uFFFF"}', char(239) // char(191) // char(191))
  call expect_call('{"t":"configure","mycall":"\uabcd"}', char(234) // char(175) // char(141))
  call expect_call('{"t":"configure","mycall":"\ud800\udc00"}',              &
       char(240) // char(144) // char(128) // char(128))
  call expect_call('{"t":"configure","mycall":"\uDBFF\uDFFF"}',              &
       char(244) // char(143) // char(191) // char(191))
  call expect_action('{"t":"ha\u006ct"}', CTRL_HALT)
  call expect_action('{"t":"ha\x"}', CTRL_PARSE_ERR)
  call expect_mode('{"t":"configure","mode":"JT\u0054Y"}', .true., MODE_JTTY)
  ! An escaped quote neither ends the value nor starts a key.
  call expect_call('{"t":"configure","mycall":"A\",\"mygrid\":\"XX","mygrid":"EM18"}', &
       'A","mygrid":', 'EM18')
  ! A string that does not decode is unreadable: the key stays unset.
  call expect_call('{"t":"configure","mycall":"A\x"}', '')
  call expect_call('{"t":"configure","mycall":"A\u12"}', '')
  call expect_call('{"t":"configure","mycall":"A\u12G4"}', '')
  call expect_call('{"t":"configure","mycall":"\ud83d"}', '')
  call expect_call('{"t":"configure","mycall":"\ude00"}', '')
  call expect_call('{"t":"configure","mycall":"\ud83dA"}', '')
  call expect_call('{"t":"configure","mycall":"\ud83d\u0041"}', '')
  call expect_call('{"t":"configure","mycall":"\ud83d\\de00"}', '')
  call expect_call('{"t":"configure","mycall":"\udfff"}', '')
  ! Frames that end inside an escape or a string never close their object.
  call expect_action('{"t":"configure","mycall":"A\u12', CTRL_PARSE_ERR)
  call expect_action('{"t":"configure","mycall":"\ud83d', CTRL_PARSE_ERR)
  call expect_action('{"t":"configure","mycall":"A\', CTRL_PARSE_ERR)
  call expect_action('{"t":"configure","mycall":"ABC}', CTRL_PARSE_ERR)
  call expect_call('{"t":"configure","mycall":"' // repeat('K', 200) // '"}', repeat('K', 12))

  ! Any JSON white space may separate tokens: before a key, around its colon
  ! and after its value, and around the object.
  call expect_action('{' // LF // '"t":"halt"}', CTRL_HALT)
  call expect_action('{"t"' // TB // ':' // CR // LF // '"halt"}', CTRL_HALT)
  call expect_action(LF // '{ "t" :' // TB // '"halt" }' // CR // LF, CTRL_HALT)
  call expect_call('{"t":"configure",' // LF // '"mycall":"K1ABC",' // TB // '"mygrid"' // CR // LF // &
       ':' // TB // '"EM18"}', 'K1ABC', 'EM18')
  call expect_aggressive('{"t":"configure",' // CR // '"aggressive":7' // LF // '}', .true., 7, '')
  call expect_aggressive('{"t":"configure",' // LF // '"aggressive":"7"}', .false., 0, 'aggressive')
  call expect_nutc('{"t":"configure",' // TB // '"nutc"' // TB // ':' // LF // '133445' // TB // '}', &
       .true., 133445, '')

  ! MSK144's three options are booleans.
  call expect_msk144('{"t":"configure","short_messages":true,"swl":false,"train":true}', &
       [.true., .true., .true.], [.true., .false., .true.], '')
  call expect_msk144('{"t":"configure","short_messages":false,"swl":true,"train":false}', &
       [.true., .true., .true.], [.false., .true., .false.], '')
  call expect_msk144('{"t":"configure","swl":true}', [.false., .true., .false.],         &
       [.false., .true., .false.], '')
  call expect_msk144('{"t":"configure","rxfreq":1500}', [.false., .false., .false.],     &
       [.false., .false., .false.], '')
  call expect_msk144('{"t":"configure","short_messages":"yes"}', [.false., .false., .false.], &
       [.false., .false., .false.], 'short_messages')
  call expect_msk144('{"t":"configure","swl":1}', [.false., .false., .false.],           &
       [.false., .false., .false.], 'swl')
  call expect_msk144('{"t":"configure","train":null}', [.false., .false., .false.],      &
       [.false., .false., .false.], 'train')
  ! phase_eq: exactly five finite JSON numbers; otherwise no value, and the
  ! frame's one error says whether its text, its type or its range is wrong.
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5,0,0]}', '',                &
       [0.d0, 0.d0, 5.d0, 0.d0, 0.d0])
  call expect_phase_eq('{"t":"configure","phase_eq":[ -1.5e2 ,0.25E-3,' // achar(9) //   &
       '1E+2,-0,' // achar(10) // '1.2345678901234567E-001 ]}', '',                     &
       [-150.d0, 0.25d-3, 100.d0, 0.d0, 1.2345678901234567d-1])
  call expect_phase_eq('{"t":"configure","rxfreq":1500}', '')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5,0]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5,0,0,0]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[ ]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,1e999,0,0]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,-1e999,0,0]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[1e999,0,0,0]}', 'range')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,"5",0,0]}', 'string')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,true,0,0]}', 'bool')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,null,0,0]}', 'null')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,[5],0,0]}', 'array')
  call expect_phase_eq('{"t":"configure","phase_eq":[[0,0,5,0,0]]}', 'array')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,{"x":5},0,0]}', 'object')
  call expect_phase_eq('{"t":"configure","phase_eq":5}', 'number')
  call expect_phase_eq('{"t":"configure","phase_eq":"[0,0,5,0,0]"}', 'string')
  call expect_phase_eq('{"t":"configure","phase_eq":true}', 'bool')
  call expect_phase_eq('{"t":"configure","phase_eq":null}', 'null')
  call expect_phase_eq('{"t":"configure","phase_eq":{"a":1}}', 'object')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,NaN,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,Infinity,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,+5,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,05,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,00,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5.,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,.5,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5e,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5/,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,/,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,2*5,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0 5,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5d3,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,0,5,0,0,]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[0,,5,0,0]}', 'text')
  call expect_phase_eq('{"t":"configure","phase_eq":[1e999,0 0,0,0]}', 'text')
  ! (An array that never closes leaves its frame's object unclosed: below.)

  ! The GUI's "Decode after EME delay" and its live audio; both are booleans.
  call expect_flags('{"t":"configure","decode_after_eme_delay":true,"live_audio":false}', &
       .true., .true., .true., .false., '')
  call expect_flags('{"t":"configure","live_audio":true}', .false., .false., .true., .true., '')
  call expect_flags('{"t":"configure","decode_after_eme_delay":"yes"}', .false., .false., &
       .false., .false., 'decode_after_eme_delay')
  call expect_flags('{"t":"configure","live_audio":1}', .false., .false., .false., .false., &
       'live_audio')
  ! A boolean is exactly true or false, then JSON white space and the , or }
  ! that ends it; any other word declines the frame, got number. A request's
  ! booleans are refused likewise.
  call expect_flags('{"t":"configure","live_audio":true ' // LF // '}', .false., .false., &
       .true., .true., '')
  call expect_flags('{"t":"configure","live_audio":false' // TB // ',"rxfreq":1500}', &
       .false., .false., .true., .false., '')
  call expect_bool_type('{"t":"configure","live_audio":tru}', 'live_audio')
  call expect_bool_type('{"t":"configure","live_audio":truex}', 'live_audio')
  call expect_bool_type('{"t":"configure","active_stations":fals}', 'active_stations')
  call expect_bool_type('{"t":"configure","a7_hold":t}', 'a7_hold')
  call expect_bool_type('{"t":"configure","a7_hold":true 1}', 'a7_hold')
  call expect_bool_type('{"t":"configure","decode_after_eme_delay":falsehood}', &
       'decode_after_eme_delay')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":1500,"final":tru}', &
       'final')

  ! A frame is one JSON object: only JSON white space may come before its {
  ! or after the } that closes it, which no } or ] inside a string is.
  call expect_action('{"t":"halt"}x', CTRL_PARSE_ERR)
  call expect_action('{"t":"halt"} {"t":"flush"}', CTRL_PARSE_ERR)
  call expect_action('{"t":"configure","rxfreq":1500}}', CTRL_PARSE_ERR)
  call expect_action('{"t":"pack","id":1,"text":"x"},', CTRL_PARSE_ERR)
  call expect_action('x{"t":"halt"}', CTRL_PARSE_ERR)
  call expect_action('{"t":"halt"', CTRL_PARSE_ERR)
  call expect_action('{"t":"halt"]', CTRL_PARSE_ERR)
  call expect_action('{"t":"configure","phase_eq":[0,0,5,0,0', CTRL_PARSE_ERR)
  call expect_action(' ' // TB // LF // '{"t":"halt"}' // CR // LF // ' ', CTRL_HALT)
  call expect_action('{"t":"configure","mycall":"]}x\"}","rxfreq":1500}', CTRL_CONFIGURE)

  ! The GUI's Aggressive setting is an integer; its Q65 pileup decoding is
  ! nexp_decode's bit 7, packed with the contest keys. A frame that leaves
  ! noise_blanker_level out sets WSJT-X's NB 0, the upper byte 3 (768).
  call expect_aggressive('{"t":"configure","aggressive":7}', .true., 7, '')
  call expect_aggressive('{"t":"configure","rxfreq":1500}', .false., 0, '')
  call expect_aggressive('{"t":"configure","aggressive":"7"}', .false., 0, 'aggressive')
  call expect_nexp('{"t":"configure","q65_pileup":true}', .true., 896, '')
  call expect_nexp('{"t":"configure","q65_pileup":false}', .true., 768, '')
  call expect_nexp('{"t":"configure","contest_type":"q65_pileup","q65_pileup":true}', .true., 897, '')
  call expect_nexp('{"t":"configure","q65_pileup":1}', .false., 0, 'q65_pileup')
  ! The GUI's Q65 Pileup activity sets both; q65_pileup in the frame wins.
  call expect_nexp('{"t":"configure","contest_type":"q65_pileup"}', .true., 897, '')
  call expect_nexp('{"t":"configure","contest_type":"q65_pileup","single_decode":true}', .true., 929, '')
  call expect_nexp('{"t":"configure","contest_type":"q65_pileup","q65_pileup":false}', .true., 769, '')
  call expect_nexp('{"t":"configure","q65_pileup":false,"contest_type":"q65_pileup"}', .true., 769, '')
  call expect_nexp('{"t":"configure","contest_type":"na_vhf"}', .true., 769, '')
  call expect_nexp('{"t":"configure","contest_type":"ww_digi"}', .true., 769, '')
  ! -3, which WSJT-X cannot send, is still the client's to choose.
  call expect_nexp('{"t":"configure","contest_type":"none","noise_blanker_level":-3}', .true., 0, '')
  ! contest_type is one of the ten activities exactly, as written: any other
  ! string is out of range, and the frame's group is not set.
  call expect_contest('{"t":"configure","contest_type":"NA_VHF"}', 'range')
  call expect_contest('{"t":"configure","contest_type":"bogus"}', 'range')
  call expect_contest('{"t":"configure","contest_type":"none "}', 'range')
  call expect_contest('{"t":"configure","contest_type":""}', 'range')
  call expect_contest('{"t":"configure","contest_type":"none' // repeat(' ', 200) // 'x"}', 'range')
  call expect_contest('{"t":"configure","contest_type":"na_vhf\x"}', 'range')
  call expect_contest('{"t":"configure","contest_type":"NA_VHF","single_decode":true}', 'range')

  ! The receive chain's keys: spectrum, low_sidelobes and ref_spectrum_clear
  ! are booleans, ref_spectrum exactly "off", "measure" or "apply" (-1:
  ! unset). spectrum_smoothing is no key: any value of it is ignored.
  call expect_receive('{"t":"configure","spectrum":true,"low_sidelobes":false,' // &
       '"ref_spectrum":"measure","ref_spectrum_clear":true}', &
       [1, 0, REF_SPECTRUM_MEASURE, 1], '', '')
  call expect_receive('{"t":"configure","ref_spectrum":"apply"}',             &
       [-1, -1, REF_SPECTRUM_APPLY, -1], '', '')
  call expect_receive('{"t":"configure","ref_spectrum":"off",' // &
       '"ref_spectrum_clear":false}', [-1, -1, REF_SPECTRUM_OFF, 0], '', '')
  call expect_receive('{"t":"configure","ref_spectrum":"\u0061pply"}',       &
       [-1, -1, REF_SPECTRUM_APPLY, -1], '', '')
  call expect_receive('{"t":"configure","spectrum":true,"spectrum_smoothing":"2"}', &
       [1, -1, -1, -1], '', '')
  call expect_receive('{"t":"configure","spectrum":1}', [-1, -1, -1, -1], 'spectrum', '')
  call expect_receive('{"t":"configure","low_sidelobes":"true"}', [-1, -1, -1, -1], &
       'low_sidelobes', '')
  call expect_receive('{"t":"configure","ref_spectrum":2}', [-1, -1, -1, -1], &
       'ref_spectrum', '')
  call expect_receive('{"t":"configure","ref_spectrum_clear":"yes"}', [-1, -1, -1, -1], &
       'ref_spectrum_clear', '')
  call expect_receive('{"t":"configure","ref_spectrum":"Apply"}', [-1, -1, -1, -1], &
       '', 'ref_spectrum')
  call expect_receive('{"t":"configure","ref_spectrum":"apply "}', [-1, -1, -1, -1], &
       '', 'ref_spectrum')
  call expect_receive('{"t":"configure","ref_spectrum":"ap\x"}', [-1, -1, -1, -1], &
       '', 'ref_spectrum')
  ! prepared_audio is a boolean (-1: unset), beside the other receive keys.
  call expect_prepared('{"t":"configure","prepared_audio":true}', 1, '')
  call expect_prepared('{"t":"configure","prepared_audio":false,"spectrum":true}', 0, '')
  call expect_prepared('{"t":"configure","spectrum":true}', -1, '')
  call expect_prepared('{"t":"configure","prepared_audio":1}', -1, 'prepared_audio')
  call expect_prepared('{"t":"configure","prepared_audio":"true"}', -1, 'prepared_audio')
  ! fast is a boolean (-1: unset): fast JT9.
  call expect_fast('{"t":"configure","mode":"JT9","fast":true}', 1, '')
  call expect_fast('{"t":"configure","fast":false,"trperiod":60}', 0, '')
  call expect_fast('{"t":"configure","mode":"JT9"}', -1, '')
  call expect_fast('{"t":"configure","fast":1}', -1, 'fast')
  call expect_fast('{"t":"configure","fast":"true"}', -1, 'fast')
  ! wspr_hash_clear is a boolean (-1: unset).
  call expect_wspr_clear('{"t":"configure","wspr_hash_clear":true}', 1, '')
  call expect_wspr_clear('{"t":"configure","mode":"WSPR","wspr_hash_clear":false}', 0, '')
  call expect_wspr_clear('{"t":"configure","mode":"WSPR"}', -1, '')
  call expect_wspr_clear('{"t":"configure","wspr_hash_clear":1}', -1, 'wspr_hash_clear')
  call expect_wspr_clear('{"t":"configure","wspr_hash_clear":"true"}', -1, 'wspr_hash_clear')

  ! Conflicting depth keys are named by their wire keys.
  call expect_conflict('{"t":"configure","depth":3,"depth_level":2}', 'depth', 'depth alone')
  call expect_conflict('{"t":"configure","depth_level":2,"q65_maxiters_level":1}', &
       'q65_maxiters_level', 'same depth_level')

  ! A utc is exactly HH:MM:SS, two digits a field, else a type error, and a
  ! time of day, else out of range. A nutc is a JSON integer and a time of
  ! day, HHMMSS from 0 to 235959 (an HHMM up to 2359 passes as HHMMSS).
  call expect_utc('{"t":"configure","utc":"23:59:59"}', .true., 235959)
  call expect_utc('{"t":"configure","utc":"00:00:00"}', .true., 0)
  call expect_utc('{"t":"configure","utc":"1\u0032:00:00"}', .true., 120000)
  call expect_utc_refused('{"t":"configure","utc":"24:00:00"}', 'range')
  call expect_utc_refused('{"t":"configure","utc":"12:60:00"}', 'range')
  call expect_utc_refused('{"t":"configure","utc":"12:00:60"}', 'range')
  call expect_utc_refused('{"t":"configure","utc":"99:99:99"}', 'range')
  call expect_utc_refused('{"t":"configure","utc":"1:2:3"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"123:00:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"99999999999:00:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"0012:0000:0005"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12:00:00 "}', 'type')
  call expect_utc_refused('{"t":"configure","utc":" 12:00:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12:00:00' // repeat(' ', 125) // 'junk"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12-00:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12:00-00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12:0a:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"13:34:45Z"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"13:34"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12:00:00:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"-1:00:00"}', 'type')
  call expect_utc_refused('{"t":"configure","utc":""}', 'type')
  call expect_utc_refused('{"t":"configure","utc":"12:00:0\x"}', 'type')
  call expect_nutc('{"t":"configure","nutc":133445}', .true., 133445, '')
  call expect_nutc('{"t":"configure","nutc":0}', .true., 0, '')
  call expect_nutc('{"t":"configure","nutc":2359}', .true., 2359, '')
  call expect_nutc('{"t":"configure","nutc":235959}', .true., 235959, '')
  call expect_nutc('{"t":"configure","nutc":-1}', .false., 0, 'range')
  call expect_nutc('{"t":"configure","nutc":240000}', .false., 0, 'range')
  call expect_nutc('{"t":"configure","nutc":1260}', .false., 0, 'range')
  call expect_nutc('{"t":"configure","nutc":126000}', .false., 0, 'range')
  call expect_nutc('{"t":"configure","nutc":235960}', .false., 0, 'range')
  call expect_nutc('{"t":"configure","rxfreq":1500}', .false., 0, '')
  call expect_nutc('{"t":"configure","nutc":133445.0}', .false., 0, 'number')
  call expect_nutc('{"t":"configure","nutc":1.33445e5}', .false., 0, 'number')
  call expect_nutc('{"t":"configure","nutc":2147483648}', .false., 0, 'number')
  call expect_nutc('{"t":"configure","nutc":05}', .false., 0, 'number')
  call expect_nutc('{"t":"configure","nutc":"133445"}', .false., 0, 'string')
  ! Every integer key takes a plain JSON integer: a number with a fraction or
  ! an exponent is the wrong type, as a string is.
  call expect_aggressive('{"t":"configure","aggressive":7.0}', .false., 0, 'aggressive')
  call expect_int_type('{"t":"configure","wspr_threads":25.0}', 'wspr_threads', 'int')
  call expect_int_type('{"t":"configure","ft8_threads":2.0}', 'ft8_threads', 'int')
  call expect_int_type('{"t":"configure","depth":3e0}', 'depth', 'int')
  call expect_int_type('{"t":"configure","depth":1E+0}', 'depth', 'int')
  call expect_int_type('{"t":"configure","rxfreq":1500.0}', 'rxfreq', 'int')
  call expect_int_type('{"t":"configure","ntol":1.5e3}', 'ntol', 'int')
  call expect_int_type('{"t":"configure","nfb":4e-0}', 'nfb', 'int')
  call expect_int_type('{"t":"configure","mode":8.0}', 'mode', 'string|int')
  call expect_int_type('{"t":"configure","submode":1.0}', 'submode', 'string|int')
  call expect_int_type('{"t":"configure","version":1.0}', 'version', 'int')
  call expect_int_type('{"t":"configure","n_trials":1e3}', 'n_trials', 'int')
  call expect_int_type('{"t":"configure","depth_level":1.0}', 'depth_level', 'int')
  call expect_int_type('{"t":"configure","noise_blanker_level":-1.5}', 'noise_blanker_level', 'int')
  call expect_int_type('{"t":"configure","qso_progress_state":0.0}', 'qso_progress_state', 'int')
  call expect_int_type('{"t":"configure","echo_spacing":10.0}', 'echo_spacing', 'int')
  call expect_int_type('{"t":"configure","mycall":"K1ABC",' // LF // '"wspr_threads":2.5' // LF // '}', &
       'wspr_threads', 'int')
  ! So is a form that is not a JSON number, and an integer that does not fit
  ! in 32 bits, as in nutc; an array or an object is named as such.
  call expect_int_type('{"t":"configure","depth":+3}', 'depth', 'int')
  call expect_int_type('{"t":"configure","depth":03}', 'depth', 'int')
  call expect_int_type('{"t":"configure","ntol":2147483648}', 'ntol', 'int')
  call expect_int_type('{"t":"configure","rxfreq":-2147483649}', 'rxfreq', 'int')
  call expect_int_type('{"t":"configure","nfb":99999999999}', 'nfb', 'int')
  call expect_int_type('{"t":"configure","ft8_threads":2*2}', 'ft8_threads', 'int')
  call expect_int_type('{"t":"configure","wspr_threads":/}', 'wspr_threads', 'int')
  call expect_int_type('{"t":"configure","version":01}', 'version', 'int')
  call expect_int_type('{"t":"configure","submode":+1}', 'submode', 'string|int')
  call expect_int_type('{"t":"configure","ft8_threads":[2]}', 'ft8_threads', 'int', 'array')
  ! A real key takes a JSON number, with or without a fraction and an
  ! exponent, and declines any other value, as an integer key does.
  call expect_trperiod('{"t":"configure","trperiod":15}', 15.d0)
  call expect_trperiod('{"t":"configure","trperiod":7.5}', 7.5d0)
  call expect_trperiod('{"t":"configure","trperiod":1.5e1}', 15.d0)
  call expect_trperiod('{"t":"configure","trperiod":-0.5E+1}', -5.d0)
  call expect_real_type('{"t":"configure","trperiod":3*15}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":1.5d1}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":+15}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":.15e2}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":15.}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":015}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":/}', 'trperiod')
  call expect_real_type('{"t":"configure","trperiod":[15]}', 'trperiod', 'array')
  call expect_real_type('{"t":"configure","dial_frequency":1.4074d7}', 'dial_frequency')
  call expect_real_type('{"t":"configure","eme_delay_seconds":/}', 'eme_delay_seconds')
  call expect_real_type('{"t":"configure","doppler":+5}', 'doppler')
  ! After a number comes only JSON white space and the , or } that ends it.
  call expect_int_type('{"t":"configure","depth":3 4}', 'depth', 'int')
  call expect_real_type('{"t":"configure","trperiod":15 4}', 'trperiod')
  call expect_depth('{"t":"configure","depth":3' // TB // LF // ' ,"rxfreq":1500}', 3)
  call expect_trperiod('{"t":"configure","trperiod":15 ' // CR // LF // '}', 15.d0)
  ! A depth level is 1, 2 or 3, WSJT-X's Fast, Normal and Deep: any other is
  ! left unpacked for the stream to decline, not read by its low bits.
  call expect_level('{"t":"configure","depth_level":2,"use_averaging":true}', 18)
  call expect_level('{"t":"configure","q65_maxiters_level":3}', 3)
  call expect_level('{"t":"configure","depth_level":9}', -1)
  call expect_level('{"t":"configure","depth_level":11,"use_averaging":true}', -1)
  call expect_level('{"t":"configure","depth_level":0}', -1)
  call expect_level('{"t":"configure","depth_level":4}', -1)
  call expect_level('{"t":"configure","depth_level":-1}', -1)
  call expect_level('{"t":"configure","q65_maxiters_level":5}', -1)
  call expect_level('{"t":"configure","q65_maxiters_level":0}', -1)
  call expect_int_type('{"t":"configure","mode":{"m":8}}', 'mode', 'string|int', 'object')
  call expect_aggressive('{"t":"configure","aggressive":+7}', .false., 0, 'aggressive')

  ! The transmitter keeps the whole call and grid; the decoder's fields keep
  ! their widths.
  call expect_station('{"t":"configure","mycall":"VE3/KJ5HST/MM","mygrid":"FN42MN12"}', &
       'VE3/KJ5HST/MM', .false., 'FN42MN12', .false.)
  call expect_call('{"t":"configure","mycall":"VE3/KJ5HST/MM","mygrid":"FN42MN12"}', &
       'VE3/KJ5HST/M', 'FN42MN')
  call expect_station('{"t":"configure","mycall":"' // repeat('K', 64) // '","mygrid":"' // &
       repeat('G', 64) // '"}', repeat('K', 64), .false., repeat('G', 64), .false.)
  call expect_station('{"t":"configure","mycall":"' // repeat('K', 65) // '","mygrid":"' // &
       repeat('G', 65) // '"}', repeat('K', 64), .true., repeat('G', 64), .true.)
  call expect_station('{"t":"configure","mycall":"' // repeat('K', 200) // '"}', &
       repeat('K', 64), .true., '', .false.)
  call expect_station('{"t":"configure","mycall":"K1\/ABC  "}', 'K1/ABC', .false., '', .false.)
  call expect_station('{"t":"configure","rxfreq":1500}', '', .false., '', .false.)
  ! White space at either end is dropped, as the GUI trims its call, before
  ! the characters are counted; the decoder's fields are as before.
  call expect_station('{"t":"configure","mycall":"  K1XYZ","mygrid":"\tEM18 \r"}', &
       'K1XYZ', .false., 'EM18', .false.)
  call expect_call('{"t":"configure","mycall":"  K1XYZ"}', '  K1XYZ')
  call expect_station('{"t":"configure","mycall":"' // repeat(' ', 70) // repeat('K', 64) // '"}', &
       repeat('K', 64), .false., '', .false.)
  call expect_station('{"t":"configure","mycall":"' // repeat('W', 64) // repeat(' ', 70) // 'Z"}', &
       repeat('W', 64), .true., '', .false.)
  call expect_station('{"t":"configure","mycall":"' // repeat(char(195) // char(169), 40) // '"}', &
       repeat(char(195) // char(169), 32), .false., '', .false.)
  ! A string that does not decode leaves the key unset and is reported.
  call expect_unreadable('{"t":"configure","mycall":"KJ5\x","mygrid":"EM18"}', .true., .false.)
  call expect_unreadable('{"t":"configure","mycall":"KJ5HST","mygrid":"EM\u12"}', .false., .true.)
  call expect_unreadable('{"t":"configure","mycall":"KJ5HST","mygrid":"EM18"}', .false., .false.)
  call expect_unreadable('{"t":"configure","rxfreq":1500,"mygrid":}', .false., .false.)

  ! Encode requests: the verbs, then each key's rule.
  call expect_action('{"t":"pack"}', CTRL_PACK)
  call expect_action('{"t":"render"}', CTRL_RENDER)
  call expect_action('{"t":"packs"}', CTRL_UNKNOWN)
  call expect_defaults('{"t":"pack","id":1,"text":"x"}')
  call expect_id('{"t":"pack","id":-2147483648,"text":"x"}', -2147483647 - 1)
  call expect_id('{"t":"pack","id":2147483647,"text":"x"}', 2147483647)
  call expect_no_id('{"t":"pack","id":2147483648,"text":"x"}')
  call expect_no_id('{"t":"pack","id":1.0,"text":"x"}')
  call expect_no_id('{"t":"pack","id":1e3,"text":"x"}')
  call expect_no_id('{"t":"pack","id":"5","text":"x"}')
  call expect_no_id('{"t":"pack","text":"x"}')
  call expect_problem('{"t":"pack","id":1,"text":"x","template":"y"}', 'template')
  call expect_problem('{"t":"pack","id":1}', 'text')
  call expect_problem('{"t":"pack","id":1,"text":5}', 'text')
  call expect_problem('{"t":"pack","id":1,"template":true}', 'template')
  call expect_template('{"t":"pack","id":1,"template":"%H %E"}', '%H %E')
  call expect_problem('{"t":"pack","id":1,"text":"x","n1mm":"y"}', 'n1mm')
  call expect_problem('{"t":"pack","id":1,"template":"x","n1mm":"y"}', 'n1mm')
  call expect_problem('{"t":"pack","id":1,"n1mm":true}', 'n1mm')
  call expect_n1mm('{"t":"pack","id":1,"n1mm":"[[JTTY:CQ]] K1ABC"}', '[[JTTY:CQ]] K1ABC')
  call expect_problem('{"t":"pack","id":1,"text":"x","template":"y","n1mm":"z"}', 'n1mm')
  call expect_render('{"t":"render","id":1,"n1mm":"[[JTTY:CQ]] K1ABC","rate":12000,"freq":1500}', 12000, 1500.d0)
  call expect_profile('{"t":"pack","id":1,"text":"x","profile":"none"}', 0)
  call expect_profile('{"t":"pack","id":1,"text":"x","profile":"field_day"}', 1)
  call expect_profile('{"t":"pack","id":1,"text":"x","profile":"rtty"}', 2)
  call expect_problem('{"t":"pack","id":1,"text":"x","profile":"unknown"}', 'profile')
  call expect_problem('{"t":"pack","id":1,"text":"x","profile":"field-day"}', 'profile')
  call expect_problem('{"t":"pack","id":1,"text":"x","profile":"rtty "}', 'profile')
  call expect_problem('{"t":"pack","id":1,"text":"x","profile":3}', 'profile')
  call expect_problem('{"t":"pack","id":1,"text":"x","final":"yes"}', 'final')
  call expect_final('{"t":"pack","id":1,"text":"x","final":false}', .false.)
  ! A request's keys after any JSON white space.
  call expect_final('{"t":"pack","id":1,"text":"x",' // LF // '"final":false}', .false.)
  call expect_final('{"t":"pack","id":1,"text":"x",' // CR // LF // TB // '"final"' // TB // ':' // &
       LF // 'false}', .false.)
  call expect_id('{"t":"pack",' // LF // '"id":7,"text":"x"}', 7)
  call expect_context('{"t":"pack","id":1,"text":"x",' // LF // '"his_call":"W9XYZ",' // TB //   &
       '"exchange":"1D EMA",' // CR // LF // '"serial":' // TB // '-131072' // LF // ',"report":-7' // &
       TB // '}', 'W9XYZ', '1D EMA', -131072, -7)
  call expect_open('{"t":"pack","id":1,"text":"x",' // LF // '"open":{' // LF // '"columns":42,' // TB // &
       '"separator":true' // LF // '}}', 42, .true.)
  call expect_render('{"t":"render","id":1,"text":"x",' // LF // '"rate":12000,' // TB // '"freq":1500.5' // &
       CR // LF // '}', 12000, 1500.5d0)
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":"107"}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":10.5}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":2147483648}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","report":"-07"}', 'report')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":null}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","his_call":7}', 'his_call')
  call expect_problem('{"t":"pack","id":1,"text":"x","exchange":false}', 'exchange')
  call expect_context('{"t":"pack","id":1,"text":"x","his_call":"W9XYZ",' // &
       '"exchange":"1D EMA","serial":-131072,"report":-7}', 'W9XYZ', '1D EMA', -131072, -7)
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500}', 'rate')
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500,"rate":44100}', 'rate')
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500,"rate":12000.0}', 'rate')
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500,"rate":"12000"}', 'rate')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":"1500"}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":199.99}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":5000.01}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":NaN}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":Infinity}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"rate":12000,"freq":1500}', 'text')
  call expect_render_problem('{"t":"render","id":1,"freq":1500}', 'text')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":1500.}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":.5e4}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":3*1500}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":+1500}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":01500}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":1500e}', 'freq')
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500,"rate":+12000}', 'rate')
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500,"rate":012000}', 'rate')
  call expect_render_problem('{"t":"render","id":1,"text":"x","freq":1500,"rate":/}', 'rate')
  call expect_render('{"t":"render","id":1,"text":"x","rate":12000,"freq":1.5e3}', 12000, 1500.d0)
  call expect_render('{"t":"render","id":1,"text":"x","rate":12000,"freq":1234.5E0}', 12000, 1234.5d0)
  call expect_render('{"t":"render","id":1,"text":"x","rate":12000,"freq":15e+2}', 12000, 1500.d0)
  call expect_render('{"t":"render","id":1,"text":"x","rate":12000,"freq":200}', 12000, 200.d0)
  call expect_render('{"t":"render","id":1,"text":"x","rate":48000,"freq":5000}', 48000, 5000.d0)
  call expect_render('{"t":"render","id":1,"text":"x","rate":48000,"freq":1234.5}', 48000, 1234.5d0)
  call expect_problem('{"t":"pack","id":1,"text":"x","rate":44100,"freq":"x"}', 'rate')
  call expect_problem('{"t":"pack","id":1,"text":"x","Text":"y"}', 'Text')
  call expect_problem('{"t":"pack","id":1,"text":"x","":1}', '""')
  call expect_accepted('{"t":"pack","id":1,"text":"x","mode":"JTTY"}')
  call expect_render_problem('{"t":"render","id":1,"text":"x","rate":12000,"freq":1500,"zz":1}', 'zz')
  ! A request is one flat object; strings may hold any character.
  ! Request integers are JSON integers, which the list-directed reader alone is not.
  call expect_id('{"t":"pack","id":-0,"text":"x"}', 0)
  call expect_no_id('{"t":"pack","id":/,"text":"x"}')
  call expect_no_id('{"t":"pack","id":3*7,"text":"x"}')
  call expect_no_id('{"t":"pack","id":+5,"text":"x"}')
  call expect_no_id('{"t":"pack","id":05,"text":"x"}')
  call expect_no_id('{"t":"pack","id":1e2,"text":"x"}')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":/}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":1*}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":+5}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":05}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":2*5}', 'serial')
  call expect_problem('{"t":"pack","id":1,"text":"x","report":/}', 'report')
  call expect_problem('{"t":"pack","id":1,"text":"x","report":-05}', 'report')
  call expect_context('{"t":"pack","id":1,"text":"x","his_call":"W","exchange":"E","serial":0,"report":-0 }', 'W', 'E', 0, 0)
  call expect_problem('{"t":"pack","id":1,"text":"x","context":{"his_call":"W9XYZ"}}', '')
  ! open, the receiver's message a request continues, is the one object a
  ! request may hold: columns from 0 to 59 and separator, nothing else.
  call expect_open('{"t":"pack","id":1,"text":"x","open":{"columns":42,"separator":true}}', 42, .true.)
  call expect_open('{"t":"pack","id":1,"open":{ "separator" : false , "columns" : 59 },"text":"x"}', 59, .false.)
  call expect_open('{"t":"pack","id":1,"text":"x","open":{"columns":0,"separator":false}}', 0, .false.)
  call expect_open('{"t":"pack","id":1,"text":"x"}', 0, .false.)
  call expect_render('{"t":"render","id":1,"text":"x","open":{"columns":7,"separator":true},"rate":12000,"freq":1500}', &
       12000, 1500.d0)
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":60,"separator":false}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":-1,"separator":false}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":5}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"separator":true}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":5,"separator":1}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":5.0,"separator":true}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":5,"separator":true,"x":1}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":{"a":1},"separator":true}}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":5}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":[1]}', 'open')
  call expect_problem('{"t":"pack","id":1,"text":"x","open":{"columns":5,"separator":true},"c":{"a":1}}', '')
  call expect_problem('{"t":"pack","id":1,"text":"x","serial":[1]}', '')
  call expect_problem('{"t":"pack","id":1,"text":"x"}{"t":"pack"}', '')
  call expect_text('{"t":"pack","id":1,"text":"{[x]}"}', '{[x]}')
  call expect_text('{"t":"pack","id":1,"text":"a\"{["}', 'a"{[')
  call expect_text('{"t":"pack","id":1,"text":"a\\","his_call":"{"}', 'a\')
  call expect_text('{"t":"pack","id":1,"text":"A\/B\\C\"D\b\f\n\r\tE\u004B\u00e9\u20AC\ud83d\ude00\uD83D\uDE00\u0000F"}', &
       'A/B\C"D' // achar(8) // achar(12) // achar(10) // achar(13) // achar(9) // 'EK' // &
       char(195) // char(169) // char(226) // char(130) // char(172) // &
       repeat(char(240) // char(159) // char(152) // char(128), 2) // achar(0) // 'F')
  call expect_problem('{"t":"pack","id":1,"text":"A\x"}', 'text')
  call expect_problem('{"t":"pack","id":1,"text":"x","his_call":"A\x"}', 'his_call')
  call expect_problem('{"t":"pack","id":1,"text":"\ud83d"}', 'text')
  call expect_problem('{"t":"pack","id":1,"text":"x","his_call":"\ud83d"}', 'his_call')
  call expect_problem('{"t":"pack","id":1,"text":"A\u12G4"}', 'text')
  call expect_problem('{"t":"pack","id":1,"text":"x","his_call":"A\u12G4"}', 'his_call')
  call expect_problem('{"t":"pack","id":1,"text":"\ude00"}', 'text')
  call expect_problem('{"t":"pack","id":1,"text":"x","his_call":"\ude00"}', 'his_call')
  call expect_problem('{"t":"pack","id":1,"text":"x","exchange":"\udc00"}', 'exchange')
  call expect_profile('{"t":"pack","id":1,"text":"x","profile":"rt\u0074y"}', 2)
  call expect_problem('{"t":"pack","id":1,"text":"abc}', 'text')
  long_text = repeat('0123456789', 10000)
  call expect_text('{"t":"pack","id":1,"text":"' // long_text // '"}', long_text)

  ! Q65 slot pack/render shares the 12 kHz symbol-FFT submode limit with decode.
  call expect_slot_accepted('{"t":"pack","id":1,"mode":"Q65","trperiod":15,"submode":"D","text":"CQ K1ABC FN42"}', 3)
  call expect_slot_accepted('{"t":"pack","id":1,"mode":"Q65","trperiod":30,"submode":"E","text":"CQ K1ABC FN42"}', 4)
  call expect_slot_accepted('{"t":"pack","id":1,"mode":"Q65","trperiod":60,"submode":"F","text":"CQ K1ABC FN42"}', 5)
  call expect_slot_accepted('{"t":"pack","id":1,"mode":"Q65","trperiod":300,"submode":"F","text":"CQ K1ABC FN42"}', 5)
  call expect_slot_problem('{"t":"pack","id":1,"mode":"Q65","trperiod":15,"submode":"E","text":"CQ K1ABC FN42"}', 'submode')
  call expect_slot_problem('{"t":"pack","id":1,"mode":"Q65","trperiod":15,"submode":"F","text":"CQ K1ABC FN42"}', 'submode')
  call expect_slot_problem('{"t":"pack","id":1,"mode":"Q65","trperiod":30,"submode":"F","text":"CQ K1ABC FN42"}', 'submode')

  if (nfail .eq. 0) then
     print '(a)', 'ALL STREAMING CONTROL CHECKS PASSED'
  else
     print '(a,i0,a)', 'STREAMING CONTROL: ', nfail, ' CHECK(S) FAILED'
     call exit(1)
  end if

contains

  subroutine expect_action(frame, expected)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: expected
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    if (action .eq. expected) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a,a,i0)', '  FAIL  ', frame, ' -> action ', action
       nfail = nfail + 1
    end if
  end subroutine expect_action

  ! set: the frame selects mode; otherwise its mode is reported invalid.
  subroutine expect_mode(frame, set, mode)
    character(len=*), intent(in) :: frame
    logical,          intent(in) :: set
    integer,          intent(in) :: mode
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    if (action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.            &
         (cfg%mode_set .eqv. set) .and. (cfg%mode_invalid .neqv. set) .and.  &
         (.not. set .or. cfg%mode .eq. mode)) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a,a,l1,a,i0)', '  FAIL  ', frame, ' -> mode_set ', cfg%mode_set, &
            ' mode ', cfg%mode
       nfail = nfail + 1
    end if
  end subroutine expect_mode

  ! The two flags as parsed, or the key a type error names.
  subroutine expect_flags(frame, eme_set, eme, live_set, live, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    logical,          intent(in) :: eme_set, eme, live_set, live
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            (cfg%decode_after_eme_delay_set .eqv. eme_set) .and.             &
            (cfg%live_audio_set .eqv. live_set) .and.                         &
            (.not. eme_set .or. (cfg%decode_after_eme_delay .eqv. eme)) .and. &
            (.not. live_set .or. (cfg%live_audio .eqv. live))
    end if
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a)', '  FAIL  ', frame
       nfail = nfail + 1
    end if
  end subroutine expect_flags

  ! The receive chain's keys as parsed, spectrum, low_sidelobes, ref_spectrum
  ! and ref_spectrum_clear (booleans 0 or 1; -1: unset), or the key a type
  ! error names, or the key out of range.
  subroutine expect_receive(frame, expected, bad_key, range_key)
    character(len=*), intent(in) :: frame, bad_key, range_key
    integer,          intent(in) :: expected(4)
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action, got(4)
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    got = -1
    if (cfg%spectrum_set) got(1) = merge(1, 0, cfg%spectrum)
    if (cfg%low_sidelobes_set) got(2) = merge(1, 0, cfg%low_sidelobes)
    if (cfg%ref_spectrum_set) got(3) = cfg%ref_spectrum
    if (cfg%ref_spectrum_clear_set) got(4) = merge(1, 0, cfg%ref_spectrum_clear)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            all(got .eq. expected) .and.                                     &
            (cfg%ref_spectrum_out_of_range .eqv. range_key .eq. 'ref_spectrum')
    end if
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a)', '  FAIL  ', frame
       nfail = nfail + 1
    end if
  end subroutine expect_receive

  ! prepared_audio as parsed (0 or 1; -1: unset), or the key a type error
  ! names.
  subroutine expect_prepared(frame, expected, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    integer,          intent(in) :: expected
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action, got
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    got = -1
    if (cfg%prepared_audio_set) got = merge(1, 0, cfg%prepared_audio)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key .and. got .eq. -1
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and. got .eq. expected
    end if
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a)', '  FAIL  ', frame
       nfail = nfail + 1
    end if
  end subroutine expect_prepared

  ! fast as parsed (0 or 1; -1: unset), or the key a type error names.
  subroutine expect_fast(frame, expected, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    integer,          intent(in) :: expected
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action, got
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    got = -1
    if (cfg%fast_set) got = merge(1, 0, cfg%fast)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key .and. got .eq. -1
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and. got .eq. expected
    end if
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a)', '  FAIL  ', frame
       nfail = nfail + 1
    end if
  end subroutine expect_fast

  ! wspr_hash_clear as parsed: 1 true, 0 false, -1 unset; or the type error.
  subroutine expect_wspr_clear(frame, expected, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    integer,          intent(in) :: expected
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action, got
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    got = -1
    if (cfg%wspr_hash_clear_set) got = merge(1, 0, cfg%wspr_hash_clear)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key .and. got .eq. -1
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and. got .eq. expected
    end if
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a)', '  FAIL  ', frame
       nfail = nfail + 1
    end if
  end subroutine expect_wspr_clear

  ! aggressive as parsed, or the key a type error names.
  subroutine expect_aggressive(frame, set, value, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    logical,          intent(in) :: set
    integer,          intent(in) :: value
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            (cfg%aggressive_set .eqv. set) .and. (.not. set .or. cfg%aggressive .eq. value)
    end if
    call report(frame, good, '')
  end subroutine expect_aggressive

  ! An integer key's value of the wrong type: a number, not a plain JSON
  ! integer of 32 bits (or got, the category given), with the expected type
  ! the key names; the key is not set.
  subroutine expect_int_type(frame, key, expected, got)
    character(len=*), intent(in)           :: frame, key, expected
    character(len=*), intent(in), optional :: got
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    character(len=8) :: category

    category = 'number'
    if (present(got)) category = got
    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. terr%present .and.          &
         trim(terr%key) .eq. key .and. trim(terr%expected) .eq. expected .and.      &
         trim(terr%got) .eq. trim(category) .and. .not. (cfg%depth_set .or. cfg%mode_set .or. &
         cfg%mode_invalid .or. cfg%submode_set .or. cfg%wspr_threads_set .or.        &
         cfg%ft8_threads_set .or. cfg%rxfreq_set .or. cfg%ntol_set .or. cfg%nfb_set .or. &
         cfg%version_set .or. cfg%n_trials_set .or.             &
         cfg%depth_level_set .or. cfg%noise_blanker_level_set .or.                   &
         cfg%qso_progress_state_set .or. cfg%echo_spacing_set), &
         'key ' // trim(terr%key) // ' expected ' // trim(terr%expected) // ' got ' // trim(terr%got))
  end subroutine expect_int_type

  ! A real key's value that is not a JSON number (or got, the category
  ! given): a type error naming the key, which is not set.
  subroutine expect_real_type(frame, key, got)
    character(len=*), intent(in)           :: frame, key
    character(len=*), intent(in), optional :: got
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    character(len=8) :: category

    category = 'number'
    if (present(got)) category = got
    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. terr%present .and.          &
         trim(terr%key) .eq. key .and. trim(terr%expected) .eq. 'real' .and.        &
         trim(terr%got) .eq. trim(category) .and. .not. (cfg%trperiod_set .or.      &
         cfg%dial_frequency_set .or. cfg%dial_frequency_out_of_range .or.           &
         cfg%eme_delay_seconds_set .or. cfg%doppler_set),                           &
         'key ' // trim(terr%key) // ' expected ' // trim(terr%expected) // ' got ' // trim(terr%got))
  end subroutine expect_real_type

  ! A boolean key's value that is not exactly true or false: a type error
  ! naming the key, got number, with no flag set.
  subroutine expect_bool_type(frame, key)
    character(len=*), intent(in) :: frame, key
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. terr%present .and.          &
         trim(terr%key) .eq. key .and. trim(terr%expected) .eq. 'bool' .and.        &
         trim(terr%got) .eq. 'number' .and. .not. (cfg%live_audio_set .or.          &
         cfg%active_stations_set .or. cfg%a7_hold_set .or. cfg%decode_after_eme_delay_set), &
         'key ' // trim(terr%key) // ' expected ' // trim(terr%expected) // ' got ' // trim(terr%got))
  end subroutine expect_bool_type

  ! trperiod taken as value, with no type error.
  subroutine expect_trperiod(frame, value)
    character(len=*), intent(in) :: frame
    real(8),          intent(in) :: value
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.     &
         cfg%trperiod_set .and. cfg%trperiod .eq. value, 'trperiod')
  end subroutine expect_trperiod

  ! The depth group packed to packed (-1: left unpacked), with no type error.
  subroutine expect_level(frame, packed)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: packed
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    if (packed .lt. 0) then
       call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.  &
            .not. cfg%ndepth_packed_set, 'depth group packed')
    else
       call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.  &
            cfg%ndepth_packed_set .and. cfg%ndepth_packed .eq. packed, 'depth group')
    end if
  end subroutine expect_level

  ! depth taken as value, with no type error.
  subroutine expect_depth(frame, value)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: value
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.     &
         cfg%depth_set .and. cfg%depth .eq. value, 'depth')
  end subroutine expect_depth

  ! contest_type as parsed: '' a known activity, 'range' out of range, with
  ! no type error and the activity group unset.
  subroutine expect_contest(frame, outcome)
    character(len=*), intent(in) :: frame, outcome
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    if (outcome .eq. 'range') then
       call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.  &
            cfg%contest_type_out_of_range .and. .not. cfg%contest_type_set, 'contest_type range')
    else
       call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.  &
            cfg%contest_type_set .and. .not. cfg%contest_type_out_of_range, 'contest_type')
    end if
  end subroutine expect_contest

  ! The type error a conflict gives.
  subroutine expect_conflict(frame, key, expected)
    character(len=*), intent(in) :: frame, key, expected
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, terr%present .and. trim(terr%key) .eq. key .and.          &
         trim(terr%expected) .eq. expected .and. trim(terr%got) .eq. 'conflict', '')
  end subroutine expect_conflict

  ! utc as parsed: set, and the HHMMSS it gives.
  subroutine expect_utc(frame, set, value)
    character(len=*), intent(in) :: frame
    logical,          intent(in) :: set
    integer,          intent(in) :: value
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.   &
         (cfg%utc_set .eqv. set) .and. (.not. set .or. cfg%utc_nutc .eq. value) .and. &
         .not. cfg%utc_out_of_range, '')
  end subroutine expect_utc

  ! A utc refused for its 'range' (the frame's range error) or its 'type'.
  subroutine expect_utc_refused(frame, outcome)
    character(len=*), intent(in) :: frame, outcome
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    good = action .eq. CTRL_CONFIGURE .and. .not. cfg%utc_set
    if (outcome .eq. 'range') then
       good = good .and. cfg%utc_out_of_range .and. .not. terr%present
    else
       good = good .and. .not. cfg%utc_out_of_range .and. terr%present .and.     &
            trim(terr%key) .eq. 'utc' .and. trim(terr%expected) .eq. 'HH:MM:SS' .and. &
            trim(terr%got) .eq. 'string'
    end if
    call report(frame, good, outcome)
  end subroutine expect_utc_refused

  ! nutc as parsed (set, value), refused for its 'range', or got, the
  ! category its type error names.
  subroutine expect_nutc(frame, set, value, got)
    character(len=*), intent(in) :: frame, got
    logical,          intent(in) :: set
    integer,          intent(in) :: value
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    if (got .eq. 'range') then
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            cfg%nutc_out_of_range .and. .not. cfg%nutc_set
    else if (len(got) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. 'nutc' .and.               &
            trim(terr%expected) .eq. 'int' .and. trim(terr%got) .eq. got .and.  &
            .not. cfg%nutc_set .and. .not. cfg%nutc_out_of_range
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            (cfg%nutc_set .eqv. set) .and. (.not. set .or. cfg%nutc .eq. value) .and. &
            .not. cfg%nutc_out_of_range
    end if
    call report(frame, good, got)
  end subroutine expect_nutc

  ! The packed nexp_decode, or the key a type error names.
  subroutine expect_nexp(frame, set, value, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    logical,          intent(in) :: set
    integer,          intent(in) :: value
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            (cfg%nexp_decode_packed_set .eqv. set) .and.                      &
            (.not. set .or. cfg%nexp_decode_packed .eq. value)
    end if
    call report(frame, good, '')
  end subroutine expect_nexp

  ! short_messages, swl and train as parsed (set, then value), or the key a
  ! type error names.
  subroutine expect_msk144(frame, set, val, bad_key)
    character(len=*), intent(in) :: frame, bad_key
    logical,          intent(in) :: set(3), val(3)
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good

    call parse_control_frame(frame, action, cfg, terr)
    if (len(bad_key) .gt. 0) then
       good = terr%present .and. trim(terr%key) .eq. bad_key .and.            &
            .not. (cfg%short_messages_set .or. cfg%swl_set .or. cfg%train_set)
    else
       good = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.      &
            all([cfg%short_messages_set, cfg%swl_set, cfg%train_set] .eqv. set) .and. &
            all(([cfg%short_messages, cfg%swl, cfg%train] .eqv. val) .or. .not. set)
    end if
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a)', '  FAIL  ', frame
       nfail = nfail + 1
    end if
  end subroutine expect_msk144

  ! phase_eq as parsed (values; absent: unset), or refused for its 'text' or
  ! 'range', or with outcome the category its type error names.
  subroutine expect_phase_eq(frame, outcome, values)
    character(len=*),  intent(in)           :: frame, outcome
    real(8),           intent(in), optional :: values(5)
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action
    logical :: good, typed

    call parse_control_frame(frame, action, cfg, terr)
    typed = terr%present .and. trim(terr%key) .eq. 'phase_eq'
    good = action .eq. CTRL_CONFIGURE
    select case (outcome)
    case ('')
       good = good .and. .not. (terr%present .or. cfg%phase_eq_malformed .or.  &
            cfg%phase_eq_out_of_range) .and. (cfg%phase_eq_set .eqv. present(values))
       if (present(values)) good = good .and. all(cfg%phase_eq .eq. values)
    case ('text')
       good = good .and. cfg%phase_eq_malformed .and. .not. (terr%present .or.   &
            cfg%phase_eq_out_of_range .or. cfg%phase_eq_set)
    case ('range')
       good = good .and. cfg%phase_eq_out_of_range .and. .not. (terr%present .or. &
            cfg%phase_eq_malformed .or. cfg%phase_eq_set)
    case default
       good = good .and. typed .and. trim(terr%expected) .eq. 'array of numbers' .and. &
            trim(terr%got) .eq. outcome .and. .not. (cfg%phase_eq_malformed .or.   &
            cfg%phase_eq_out_of_range .or. cfg%phase_eq_set)
    end select
    if (good) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a,a,l1,a,l1,a,l1,a,a,a,5(1x,es24.16))', '  FAIL  ', frame, ' -> set ', &
            cfg%phase_eq_set, ' text ', cfg%phase_eq_malformed, ' range ',          &
            cfg%phase_eq_out_of_range, ' got ', trim(terr%got), ' values', cfg%phase_eq
       nfail = nfail + 1
    end if
  end subroutine expect_phase_eq



  ! The frame sets mycall to these bytes ('' expects it unset), and mygrid
  ! to grid when one is given; no type error either way.
  subroutine expect_call(frame, mycall, grid)
    character(len=*), intent(in)           :: frame, mycall
    character(len=*), intent(in), optional :: grid
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action, k
    logical :: ok

    call parse_control_frame(frame, action, cfg, terr)
    ok = action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.            &
         (cfg%mycall_set .eqv. len(mycall) .gt. 0) .and. cfg%mycall .eq. mycall
    if (present(grid)) ok = ok .and. cfg%mygrid_set .and. cfg%mygrid .eq. grid
    if (ok) then
       print '(a,a)', '  PASS  ', frame
    else
       print '(a,a,a,l1,a,12(1x,i0))', '  FAIL  ', frame, ' -> mycall_set ',   &
            cfg%mycall_set, ' bytes', [(iachar(cfg%mycall(k:k)), k = 1, 12)]
       nfail = nfail + 1
    end if
  end subroutine expect_call

  subroutine report(frame, ok, why)
    character(len=*), intent(in) :: frame, why
    logical,          intent(in) :: ok
    if (ok) then
       print '(a,a)', '  PASS  ', frame(1:min(len(frame), 100))
    else
       print '(a,a,a,a)', '  FAIL  ', frame(1:min(len(frame), 100)), ' -> ', why
       nfail = nfail + 1
    end if
  end subroutine report

  ! The transmitter's copies of mycall and mygrid ('' expects the key unset).
  subroutine expect_station(frame, call_tx, call_long, grid_tx, grid_long)
    character(len=*), intent(in) :: frame, call_tx, grid_tx
    logical,          intent(in) :: call_long, grid_long
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.   &
         (cfg%mycall_set .eqv. len(call_tx) .gt. 0) .and. cfg%mycall_tx .eq. call_tx .and. &
         (cfg%mycall_tx_long .eqv. call_long) .and.                              &
         (cfg%mygrid_set .eqv. len(grid_tx) .gt. 0) .and. cfg%mygrid_tx .eq. grid_tx .and. &
         (cfg%mygrid_tx_long .eqv. grid_long), 'transmitter copies')
  end subroutine expect_station

  subroutine expect_unreadable(frame, call_unreadable, grid_unreadable)
    character(len=*), intent(in) :: frame
    logical,          intent(in) :: call_unreadable, grid_unreadable
    type(configure_fields)   :: cfg
    type(control_type_error) :: terr
    integer :: action

    call parse_control_frame(frame, action, cfg, terr)
    call report(frame, action .eq. CTRL_CONFIGURE .and. .not. terr%present .and.   &
         (cfg%mycall_unreadable .eqv. call_unreadable) .and.                     &
         (cfg%mygrid_unreadable .eqv. grid_unreadable) .and.                     &
         .not. (call_unreadable .and. cfg%mycall_set) .and.                      &
         .not. (grid_unreadable .and. cfg%mygrid_set), 'unreadable flags')
  end subroutine expect_unreadable

  ! A pack request that reads with no problem.
  logical function accepted(frame, req)
    character(len=*),     intent(in)  :: frame
    type(encode_request), intent(out) :: req
    call parse_encode_request(frame, req)
    accepted = req%id_ok .and. len(req%problem) .eq. 0
  end function accepted

  subroutine expect_accepted(frame)
    character(len=*), intent(in) :: frame
    type(encode_request) :: req
    call report(frame, accepted(frame, req), req%problem)
  end subroutine expect_accepted

  ! Every key absent: final, profile none, empty context strings, and no
  ! serial or report.
  subroutine expect_defaults(frame)
    character(len=*), intent(in) :: frame
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%id .eq. 1 .and.  &
         .not. req%is_template .and. req%text .eq. 'x' .and. len(req%text) .eq. 1 .and. &
         req%final .and. req%profile .eq. 0 .and. len(req%his_call) .eq. 0 .and.  &
         len(req%exchange) .eq. 0 .and. .not. req%serial_given .and.           &
         .not. req%report_given, 'not the defaults')
  end subroutine expect_defaults

  subroutine expect_id(frame, id)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: id
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%id .eq. id, 'id')
  end subroutine expect_id

  subroutine expect_no_id(frame)
    character(len=*), intent(in) :: frame
    type(encode_request) :: req
    call parse_encode_request(frame, req)
    call report(frame, .not. req%id_ok, 'id accepted')
  end subroutine expect_no_id

  ! The pack request has an id and a problem with key ('' for none).
  subroutine expect_problem(frame, key)
    character(len=*), intent(in) :: frame, key
    type(encode_request) :: req
    call parse_encode_request(frame, req)
    call report_problem(frame, req, key)
  end subroutine expect_problem

  subroutine report_problem(frame, req, key)
    character(len=*),     intent(in) :: frame, key
    type(encode_request), intent(in) :: req
    call report(frame, req%id_ok .and. len(req%problem) .gt. 0 .and.         &
         req%problem_key .eq. key .and. len(req%problem_key) .eq. len(key),     &
         'key ' // req%problem_key // ': ' // req%problem)
  end subroutine report_problem

  subroutine expect_template(frame, template)
    character(len=*), intent(in) :: frame, template
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%is_template .and. &
         .not. req%is_n1mm .and. req%text .eq. template .and.               &
         len(req%text) .eq. len(template), 'template')
  end subroutine expect_template

  subroutine expect_n1mm(frame, text)
    character(len=*), intent(in) :: frame, text
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%is_n1mm .and.          &
         .not. req%is_template .and. req%text .eq. text .and.               &
         len(req%text) .eq. len(text), 'n1mm')
  end subroutine expect_n1mm

  ! The text's exact bytes.
  subroutine expect_text(frame, text)
    character(len=*), intent(in) :: frame, text
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. .not. req%is_template .and. &
         .not. req%is_n1mm .and. len(req%text) .eq. len(text) .and.           &
         req%text .eq. text, 'text bytes')
  end subroutine expect_text

  subroutine expect_profile(frame, profile)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: profile
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%profile .eq. profile, 'profile')
  end subroutine expect_profile

  subroutine expect_final(frame, final)
    character(len=*), intent(in) :: frame
    logical,          intent(in) :: final
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. (req%final .eqv. final), 'final')
  end subroutine expect_final

  subroutine expect_context(frame, his_call, exchange, serial, report_value)
    character(len=*), intent(in) :: frame, his_call, exchange
    integer,          intent(in) :: serial, report_value
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%his_call .eq. his_call .and. &
         len(req%his_call) .eq. len(his_call) .and. req%exchange .eq. exchange .and. &
         len(req%exchange) .eq. len(exchange) .and. req%serial_given .and.        &
         req%serial .eq. serial .and. req%report_given .and. req%report .eq. report_value, &
         'context')
  end subroutine expect_context

  subroutine expect_open(frame, columns, separator)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: columns
    logical,          intent(in) :: separator
    type(encode_request) :: req
    call report(frame, accepted(frame, req) .and. req%open_columns .eq. columns .and. &
         (req%open_separator .eqv. separator), 'open')
  end subroutine expect_open

  subroutine expect_render_problem(frame, key)
    character(len=*), intent(in) :: frame, key
    type(encode_request) :: req
    call parse_render_request(frame, req)
    call report_problem(frame, req, key)
  end subroutine expect_render_problem

  subroutine expect_render(frame, rate, freq)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: rate
    real(8),          intent(in) :: freq
    type(encode_request) :: req
    call parse_render_request(frame, req)
    call report(frame, req%id_ok .and. len(req%problem) .eq. 0 .and. req%rate .eq. rate .and. &
         req%freq .eq. freq, 'render')
  end subroutine expect_render

  subroutine expect_slot_accepted(frame, expected_submode)
    character(len=*), intent(in) :: frame
    integer,          intent(in) :: expected_submode
    type(slot_request) :: req
    call parse_slot_request(frame, .false., req)
    call report(frame, req%id_ok .and. len(req%problem) .eq. 0 .and. &
         req%submode .eq. expected_submode, 'slot accepted')
  end subroutine expect_slot_accepted

  subroutine expect_slot_problem(frame, key)
    character(len=*), intent(in) :: frame, key
    type(slot_request) :: req
    call parse_slot_request(frame, .false., req)
    call report(frame, req%id_ok .and. len(req%problem) .gt. 0 .and. &
         req%problem_key .eq. key, 'slot problem key')
  end subroutine expect_slot_problem

end program test_streaming_control
