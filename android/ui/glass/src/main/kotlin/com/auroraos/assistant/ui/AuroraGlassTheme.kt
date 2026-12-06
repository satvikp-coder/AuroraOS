package com.auroraos.assistant.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LocalContentColor
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

object AuroraColors {
    val DeepSpace = Color(0xFF070B14)
    val DeepSlate = Color(0xFF0D1424)
    val AuroraTeal = Color(0xFF2DD4BF)
    val AuroraBlue = Color(0xFF38BDF8)
    val AuroraViolet = Color(0xFF818CF8)
    val GlassSurfaceDark = Color(0xFF131D31)
    val GlassSurfaceElevated = Color(0xFF1A2742)
    val GlassBorderDark = Color(0xFF283A5C)
    val GlassSurfaceLight = Color(0xFFFFFFFF)
    val GlassBorderLight = Color(0xFFCBD9EA)
    val DangerRed = Color(0xFFF87171)
    val WarnAmber = Color(0xFFFBBF24)
    val OkGreen = Color(0xFF34D399)
}

private val DarkScheme =
    darkColorScheme(
        primary = AuroraColors.AuroraBlue,
        onPrimary = Color(0xFF031926),
        primaryContainer = Color(0xFF0E344D),
        onPrimaryContainer = Color(0xFFE2F1FF),
        secondary = AuroraColors.AuroraTeal,
        onSecondary = Color(0xFF042622),
        secondaryContainer = Color(0xFF103A38),
        onSecondaryContainer = Color(0xFFCFFAFE),
        tertiary = AuroraColors.AuroraViolet,
        onTertiary = Color(0xFF13113A),
        background = AuroraColors.DeepSpace,
        onBackground = Color(0xFFF1F5F9),
        surface = AuroraColors.DeepSlate,
        onSurface = Color(0xFFF1F5F9),
        surfaceVariant = AuroraColors.GlassSurfaceDark,
        onSurfaceVariant = Color(0xFF94A3B8),
        outline = AuroraColors.GlassBorderDark,
    )

private val LightScheme =
    lightColorScheme(
        primary = Color(0xFF0F766E),
        onPrimary = Color.White,
        primaryContainer = Color(0xFFCCFBF1),
        onPrimaryContainer = Color(0xFF134E4A),
        secondary = Color(0xFF0284C7),
        onSecondary = Color.White,
        secondaryContainer = Color(0xFFE0F2FE),
        onSecondaryContainer = Color(0xFF0F172A),
        background = Color(0xFFE2E8F0),
        onBackground = Color(0xFF0F172A),
        surface = AuroraColors.GlassSurfaceLight,
        onSurface = Color(0xFF0F172A),
        surfaceVariant = Color(0xFFF1F5F9),
        onSurfaceVariant = Color(0xFF334155),
        outline = Color(0x66475569),
    )

@Composable
fun AuroraGlassTheme(
    darkTheme: Boolean = true,
    content: @Composable () -> Unit,
) {
    val scheme = if (darkTheme) DarkScheme else LightScheme
    MaterialTheme(colorScheme = scheme) {
        CompositionLocalProvider(LocalContentColor provides scheme.onSurface) {
            content()
        }
    }
}

fun Modifier.auroraGlassCard(darkTheme: Boolean = true): Modifier {
    val shape = RoundedCornerShape(18.dp)
    val bg = if (darkTheme) AuroraColors.GlassSurfaceDark else AuroraColors.GlassSurfaceLight
    val border = if (darkTheme) AuroraColors.GlassBorderDark else AuroraColors.GlassBorderLight
    return this
        .clip(shape)
        .background(bg)
        .border(1.dp, border, shape)
}

fun auroraBackdropBrush(darkTheme: Boolean = true): Brush =
    if (darkTheme) {
        Brush.verticalGradient(listOf(Color(0xFF070B14), Color(0xFF0F172A), Color(0xFF0A192F)))
    } else {
        Brush.verticalGradient(listOf(Color(0xFFE0F2FE), Color(0xFFF8FAFC), Color(0xFFE2E8F0)))
    }
