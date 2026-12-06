; JAWS scripts for TotalMix Access.
;
; When Up or Down Arrow moves a slider, JAWS speaks the slider itself, from what it saw last,
; so it said the value from before the key press. TotalMix Access moves its sliders without
; telling JAWS and announces the new value itself, so JAWS should say nothing here.

Int Function ShouldSayFunctionsSpeakSlider (int theTypeCode)
return 0 ; false: the app says the value
EndFunction

Script ScriptFileName () ; JAWSKey+Q
ScriptAndAppNames ("TotalMix Access")
EndScript
