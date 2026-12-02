package com.auroraos.assistant.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

object AuroraColors {
    val DeepSpace = Color(0xFF0A0F1E)
    val AuroraTeal = Color(0xFF2DD4BF)
    val AuroraBlue = Color(0xFF38BDF8)
    val GlassSurfaceDark = Color(0xCC131C31)
    val GlassBorderDark = Color(0x40FFFFFF)
    val GlassSurfaceLight = Color(0xCCF8FAFC)
    val GlassBorderLight = Color(0x400F172A)
    val DangerRed = Color(0xFFEF4444)
    val WarnAmber = Color(0xFFF59E0B)
    val OkGreen = Color(0xFF10B981)
}

private val DarkScheme = darkColorScheme(
    primary = AuroraColors.AuroraTeal,
    secondary = AuroraColors.AuroraBlue,
    background = AuroraColors.DeepSpace,
    surface = AuroraColors.GlassSurfaceDark,
    onBackground = Color(0xFFF1F5F9),
    onSurface = Color(0xFFF1F5F9)
)

private val LightScheme = lightColorScheme(
    primary = Color(0xFF0F766E),
    secondary = Color(0xFF0284C7),
    background = Color(0xFFE2E8F0),
    surface = AuroraColors.GlassSurfaceLight,
    onBackground = Color(0xFF0F172A),
    onSurface = Color(0xFF0F172A)
)

@Composable
fun AuroraGlassTheme(darkTheme: Boolean = true, content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = if (darkTheme) DarkScheme else LightScheme,
        content = content
    )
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

fun auroraBackdropBrush(darkTheme: Boolean = true): Brush = if (darkTheme) {
    Brush.verticalGradient(listOf(Color(0xFF070B14), Color(0xFF0F172A), Color(0xFF0A192F)))
} else {
    Brush.verticalGradient(listOf(Color(0xFFE0F2FE), Color(0xFFF1F5F9), Color(0xFFE2E8F0)))
}
