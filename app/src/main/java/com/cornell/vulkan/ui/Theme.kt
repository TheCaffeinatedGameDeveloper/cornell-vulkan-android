package com.cornell.vulkan.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.sp

object OledColors {
    val Black = Color(0xFF000000)
    val Surface = Color(0xFF0A0A0A)
    val Border = Color(0xFF262626)
    val TextPrimary = Color(0xFFFFFFFF)
    val TextMuted = Color(0xFFA3A3A3)
    val AccentGreen = Color(0xFF00FF88)
    val PerfCyan = Color(0xFF00E5FF)
    val WarnAmber = Color(0xFFFFB800)
    val ErrorRed = Color(0xFFFF4444)
}

private val OledScheme = darkColorScheme(
    primary = OledColors.AccentGreen,
    onPrimary = OledColors.Black,
    background = OledColors.Black,
    onBackground = OledColors.TextPrimary,
    surface = OledColors.Surface,
    onSurface = OledColors.TextPrimary,
    outline = OledColors.Border,
    error = OledColors.ErrorRed
)

private val MonoTypography = Typography(
    bodySmall = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 11.sp, color = OledColors.TextPrimary),
    bodyMedium = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 12.sp, color = OledColors.TextPrimary),
    labelSmall = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 10.sp, color = OledColors.TextMuted),
    labelMedium = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 11.sp, color = OledColors.TextPrimary),
    titleSmall = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 13.sp, color = OledColors.AccentGreen)
)

@Composable
fun CornellOledTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = OledScheme,
        typography = MonoTypography,
        content = content
    )
}
