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
    val DeepSpace = Color(0xFF090D16)
    val AuroraTeal = Color(0xFF2DD4BF)
    val AuroraBlue = Color(0xFF38BDF8)
    val GlassSurfaceDark = Color(0xE6162033)
    val GlassBorderDark = Color(0x4D94A3B8)
    val GlassSurfaceLight = Color(0xF2FFFFFF)
    val GlassBorderLight = Color(0x400F172A)
    val DangerRed = Color(0xFFF87171)
    val WarnAmber = Color(0xFFFBBF24)
    val OkGreen = Color(0xFF34D399)
}

private val DarkScheme =
    darkColorScheme(
        primary = AuroraColors.AuroraTeal,
        onPrimary = Color(0xFF042F2E),
        primaryContainer = Color(0xFF134E4A),
        onPrimaryContainer = Color(0xFFCCFBF1),
        secondary = AuroraColors.AuroraBlue,
        onSecondary = Color(0xFF082F49),
        secondaryContainer = Color(0xFF1E293B),
        onSecondaryContainer = Color(0xFFF8FAFC),
        background = AuroraColors.DeepSpace,
        onBackground = Color(0xFFF8FAFC),
        surface = AuroraColors.GlassSurfaceDark,
        onSurface = Color(0xFFF8FAFC),
        surfaceVariant = Color(0xFF1E293B),
        onSurfaceVariant = Color(0xFFCBD5E1),
        outline = Color(0x6694A3B8),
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
