; JAWS scripts for TotalMix Access.
;
; When Up or Down Arrow moves a slider, JAWS speaks the slider itself, from what it saw last,
; so it said the value from before the key press. TotalMix Access moves its sliders without
; telling JAWS and announces the new value itself, so JAWS should say nothing here.

Int Function ShouldSayFunctionsSpeakSlider (int theTypeCode)
return 0 ; false: the app says the value
EndFunction

; TotalMix Access speaks through UIA notifications, marked "important, most recent", so each one
; should replace the last. JAWS ignores that and queues them, so a new announcement waited for the
; previous one to finish. Stop speech first, then let JAWS speak it as usual.

Void Function UIANotificationEvent (int notificationKind, int notificationProcessing, string displayString, string activityId, string appName)
if activityId == "TotalMixAccess.Announcement" then
	StopSpeech ()
endIf
UIANotificationEvent (notificationKind, notificationProcessing, displayString, activityId, appName)
EndFunction

Script ScriptFileName () ; JAWSKey+Q
ScriptAndAppNames ("TotalMix Access")
EndScript
