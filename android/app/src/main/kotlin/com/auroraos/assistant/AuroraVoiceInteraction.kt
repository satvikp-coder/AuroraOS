package com.auroraos.assistant

import android.content.Context
import android.content.Intent
import android.os.Bundle
import android.service.voice.VoiceInteractionService
import android.service.voice.VoiceInteractionSession
import android.service.voice.VoiceInteractionSessionService
import android.view.View
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView

class AuroraVoiceInteractionService : VoiceInteractionService()

class AuroraVoiceInteractionSessionService : VoiceInteractionSessionService() {
    override fun onNewSession(args: Bundle?): VoiceInteractionSession {
        return AuroraVoiceInteractionSession(this)
    }
}

class AuroraVoiceInteractionSession(context: Context) : VoiceInteractionSession(context) {
    override fun onCreateContentView(): View {
        return LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(48, 48, 48, 48)
            addView(
                TextView(context).apply {
                    text = context.getString(R.string.assistant_session_title)
                    textSize = 20f
                },
            )
            addView(
                Button(context).apply {
                    text = context.getString(R.string.assistant_talk)
                    contentDescription = context.getString(R.string.assistant_talk_desc)
                    setOnClickListener {
                        startAssistantActivity(
                            Intent(context, MainActivity::class.java)
                                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                        )
                        finish()
                    }
                },
            )
            addView(
                Button(context).apply {
                    text = context.getString(R.string.assistant_type)
                    setOnClickListener {
                        startAssistantActivity(
                            Intent(context, MainActivity::class.java)
                                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                        )
                        finish()
                    }
                },
            )
        }
    }

    override fun onHide() {
        super.onHide()
        finish()
    }
}
