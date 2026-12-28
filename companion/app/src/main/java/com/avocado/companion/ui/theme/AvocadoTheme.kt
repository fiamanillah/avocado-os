package com.avocado.companion.ui.theme

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.DeleteSweep
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.Search
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.Typography
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.res.painterResource
import com.avocado.companion.R
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

// Rich Botanical Avocado Color Palette
val InkBlack = Color(0xFF1B2D16)         // Deep Avocado Skin Ink
val ObsidianHud = Color(0xFF1D3118)      // Deep Rind Banner Surface
val AvocadoRindDark = Color(0xFF2C4823)  // Rich Rind Gradient End
val PaperBg = Color(0xFFF5F6EF)          // Creamy Natural Paper
val CardWhite = Color(0xFFFFFFFF)        // Studio Card White
val MutedGray = Color(0xFF5B6653)        // Earthy Sage Muted
val BorderGray = Color(0xFFD6DFC2)       // Crisp Leaf Hairline
val AvocadoSage = Color(0xFF568203)      // Ripe Avocado Flesh Green
val AvocadoPine = Color(0xFF1B2D16)      // Deep Skin Ink
val AvocadoSoft = Color(0xFFE9F1D4)      // Creamy Avocado Butter Tint
val CyberGlow = Color(0xFFB7CE63)        // Luminous Lime-Avocado Accent
val OchreAccent = Color(0xFF8C5327)      // Warm Avocado Pit Brown
val OchreSoft = Color(0xFFF6EBE1)        // Soft Pit Tint
val SurfaceWarm = Color(0xFFECF0DF)      // Warm Sage Tinted Card Surface

private val AvocadoColors = lightColorScheme(
    primary = InkBlack,
    onPrimary = Color.White,
    primaryContainer = AvocadoSoft,
    onPrimaryContainer = InkBlack,
    secondary = AvocadoSage,
    onSecondary = Color.White,
    secondaryContainer = AvocadoSoft,
    onSecondaryContainer = InkBlack,
    tertiary = OchreAccent,
    background = PaperBg,
    onBackground = InkBlack,
    surface = CardWhite,
    onSurface = InkBlack,
    surfaceVariant = SurfaceWarm,
    onSurfaceVariant = MutedGray,
    outline = BorderGray
)

val MonoMetricStyle = TextStyle(
    fontFamily = FontFamily.Monospace,
    fontWeight = FontWeight.SemiBold,
    fontSize = 11.sp,
    letterSpacing = 0.2.sp
)

private val AvocadoTypography = Typography(
    headlineSmall = TextStyle(fontFamily = FontFamily.Serif, fontWeight = FontWeight.Bold, fontSize = 23.sp, letterSpacing = (-0.3).sp),
    titleLarge = TextStyle(fontWeight = FontWeight.Bold, fontSize = 19.sp, letterSpacing = (-0.2).sp),
    titleMedium = TextStyle(fontWeight = FontWeight.SemiBold, fontSize = 15.5.sp),
    bodyMedium = TextStyle(fontSize = 14.sp, lineHeight = 20.sp),
    bodySmall = TextStyle(fontSize = 12.5.sp, lineHeight = 17.sp),
    labelMedium = TextStyle(fontWeight = FontWeight.SemiBold, fontSize = 12.sp),
    labelSmall = TextStyle(fontWeight = FontWeight.Medium, fontSize = 11.sp)
)

@Composable
fun AvocadoTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = AvocadoColors,
        typography = AvocadoTypography,
        content = content
    )
}

@Composable
fun CompactSearchBar(
    value: String,
    onValueChange: (String) -> Unit,
    placeholder: String,
    modifier: Modifier = Modifier
) {
    Surface(
        modifier = modifier.height(42.dp),
        shape = RoundedCornerShape(12.dp),
        color = CardWhite,
        border = BorderStroke(1.dp, BorderGray)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Icon(
                Icons.Outlined.Search,
                contentDescription = null,
                tint = AvocadoSage,
                modifier = Modifier.size(18.dp)
            )
            Spacer(Modifier.width(8.dp))
            Box(
                modifier = Modifier.weight(1f),
                contentAlignment = Alignment.CenterStart
            ) {
                if (value.isEmpty()) {
                    Text(
                        placeholder,
                        style = MaterialTheme.typography.bodyMedium,
                        color = MutedGray,
                        maxLines = 1
                    )
                }
                BasicTextField(
                    value = value,
                    onValueChange = onValueChange,
                    singleLine = true,
                    textStyle = MaterialTheme.typography.bodyMedium.copy(color = InkBlack),
                    cursorBrush = SolidColor(AvocadoSage),
                    modifier = Modifier.fillMaxWidth()
                )
            }
            if (value.isNotEmpty()) {
                Icon(
                    Icons.Outlined.Close,
                    contentDescription = "Clear",
                    tint = MutedGray,
                    modifier = Modifier
                        .size(18.dp)
                        .clip(CircleShape)
                        .clickable { onValueChange("") }
                )
            }
        }
    }
}

@Composable
fun ConnectionStatusBadge(
    connected: Boolean,
    label: String,
    onClick: () -> Unit
) {
    Surface(
        shape = RoundedCornerShape(999.dp),
        color = if (connected) CyberGlow.copy(alpha = 0.20f) else SurfaceWarm,
        border = BorderStroke(1.dp, if (connected) CyberGlow else BorderGray),
        modifier = Modifier.clickable(onClick = onClick)
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp)
        ) {
            Box(
                modifier = Modifier
                    .size(7.dp)
                    .clip(CircleShape)
                    .background(if (connected) AvocadoSage else MutedGray)
            )
            Text(
                label,
                style = MonoMetricStyle.copy(fontSize = 10.5.sp),
                color = if (connected) InkBlack else MutedGray,
                maxLines = 1
            )
        }
    }
}

@Composable
fun CategoryDropdownSelector(
    selectedCategory: String,
    availableCategories: List<String>,
    onSelectCategory: (String) -> Unit,
    onCreateCategory: ((String) -> Unit)? = null,
    label: String = "Category",
    modifier: Modifier = Modifier
) {
    var expanded by remember { mutableStateOf(false) }
    var showCreateDialog by remember { mutableStateOf(false) }
    var newName by remember { mutableStateOf("") }

    val options = remember(availableCategories, selectedCategory) {
        (listOf("Uncategorized") + availableCategories + listOfNotNull(selectedCategory.takeIf { it.isNotBlank() }))
            .map { it.trim() }
            .filter { it.isNotEmpty() }
            .distinct()
            .sortedWith(compareBy<String> { it != "Uncategorized" }.thenBy { it.lowercase() })
    }

    Box(modifier = modifier) {
        Surface(
            shape = RoundedCornerShape(12.dp),
            color = SurfaceWarm,
            border = BorderStroke(1.dp, BorderGray),
            modifier = Modifier
                .fillMaxWidth()
                .clickable { expanded = true }
        ) {
            Row(
                modifier = Modifier.padding(horizontal = 12.dp, vertical = 10.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text(label.uppercase(), style = MonoMetricStyle.copy(fontSize = 10.sp), color = AvocadoSage)
                    Spacer(Modifier.height(2.dp))
                    Text(
                        selectedCategory.ifBlank { "Uncategorized" },
                        style = MaterialTheme.typography.bodyMedium,
                        fontWeight = FontWeight.SemiBold,
                        color = InkBlack
                    )
                }
                Icon(Icons.Outlined.KeyboardArrowDown, contentDescription = "Select category", tint = InkBlack)
            }
        }

        DropdownMenu(
            expanded = expanded,
            onDismissRequest = { expanded = false }
        ) {
            options.forEach { cat ->
                DropdownMenuItem(
                    text = {
                        Text(
                            cat,
                            fontWeight = if (cat.equals(selectedCategory, true)) FontWeight.Bold else FontWeight.Normal,
                            color = if (cat.equals(selectedCategory, true)) AvocadoSage else InkBlack
                        )
                    },
                    onClick = {
                        onSelectCategory(cat)
                        expanded = false
                    }
                )
            }
            if (onCreateCategory != null) {
                HorizontalDivider(color = BorderGray)
                DropdownMenuItem(
                    leadingIcon = { Icon(Icons.Outlined.Add, contentDescription = null, tint = AvocadoSage) },
                    text = { Text("Create New Category...", fontWeight = FontWeight.SemiBold, color = AvocadoSage) },
                    onClick = {
                        expanded = false
                        showCreateDialog = true
                    }
                )
            }
        }
    }

    if (showCreateDialog && onCreateCategory != null) {
        AlertDialog(
            onDismissRequest = { showCreateDialog = false },
            title = { Text("New Category") },
            text = {
                OutlinedTextField(
                    value = newName,
                    onValueChange = { newName = it },
                    label = { Text("Category name (e.g. Dune, History)") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth()
                )
            },
            confirmButton = {
                Button(onClick = {
                    val clean = newName.trim()
                    if (clean.isNotEmpty()) {
                        onCreateCategory(clean)
                        onSelectCategory(clean)
                    }
                    newName = ""
                    showCreateDialog = false
                }) { Text("Create & Select") }
            },
            dismissButton = {
                TextButton(onClick = { showCreateDialog = false }) { Text("Cancel") }
            }
        )
    }
}

/**
 * Smart Category Deletion Dialog: when deleting a category that still holds books,
 * lets the user decide whether to move them to another category, reset to Uncategorized,
 * or also clear their sync records on device/server.
 */
@Composable
fun SmartDeleteCategoryDialog(
    categoryName: String,
    bookCountInCategory: Int,
    otherCategories: List<String>,
    onConfirmDelete: (moveToCategory: String, clearSyncToo: Boolean) -> Unit,
    onDismiss: () -> Unit
) {
    var moveTarget by remember(otherCategories) {
        mutableStateOf(otherCategories.firstOrNull { !it.equals(categoryName, true) } ?: "Uncategorized")
    }
    var clearSyncToo by remember { mutableStateOf(false) }

    AlertDialog(
        onDismissRequest = onDismiss,
        icon = { Icon(Icons.Outlined.DeleteSweep, contentDescription = null, tint = MaterialTheme.colorScheme.error) },
        title = { Text("Delete '$categoryName'?") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                if (bookCountInCategory > 0) {
                    Text(
                        "This category currently contains $bookCountInCategory book${if (bookCountInCategory == 1) "" else "s"}. Choose what happens to them:",
                        style = MaterialTheme.typography.bodySmall,
                        color = MutedGray
                    )
                    CategoryDropdownSelector(
                        selectedCategory = moveTarget,
                        availableCategories = otherCategories.filterNot { it.equals(categoryName, true) },
                        onSelectCategory = { moveTarget = it },
                        onCreateCategory = null,
                        label = "Reassign Books To"
                    )
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Checkbox(checked = clearSyncToo, onCheckedChange = { clearSyncToo = it })
                        Text(
                            "Also reset reading progress & sync records for these $bookCountInCategory books",
                            style = MaterialTheme.typography.bodySmall
                        )
                    }
                } else {
                    Text("No books are assigned to '$categoryName'. Remove it cleanly?", style = MaterialTheme.typography.bodyMedium)
                }
            }
        },
        confirmButton = {
            Button(
                onClick = { onConfirmDelete(moveTarget, clearSyncToo) },
                colors = ButtonDefaults.buttonColors(containerColor = MaterialTheme.colorScheme.error)
            ) { Text("Delete Category") }
        },
        dismissButton = {
            TextButton(onClick = onDismiss) { Text("Cancel") }
        }
    )
}

@Composable
fun AvocadoLogoBadge(sizeDp: Int = 36, modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier.size(sizeDp.dp),
        shape = RoundedCornerShape((sizeDp * 0.28f).dp),
        color = ObsidianHud,
        border = BorderStroke(1.dp, CyberGlow.copy(alpha = 0.45f))
    ) {
        Image(
            painter = painterResource(id = R.drawable.ic_launcher_foreground),
            contentDescription = "Avocado Companion",
            modifier = Modifier.size(sizeDp.dp)
        )
    }
}
