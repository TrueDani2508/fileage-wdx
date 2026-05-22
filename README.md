# FileAge WDX

FileAge WDX is a Total Commander content plugin that adds one custom-column field:

```text
Age
```

The field is numeric and can be displayed in these units:

```text
seconds | minutes | hours | days | weeks | months | years
```

By default, age means elapsed time since the file or directory was last modified. Future timestamps are clamped to `0`.

The visible column text includes a compact unit suffix, for example:

```text
59 sec
6 min
2 d
```

The value remains numeric internally, so Total Commander can still sort and filter the column as a number.

## Unit Notes

Seconds, minutes, hours, days, and weeks are exact duration conversions.

The visible value automatically promotes units:

```text
0-59 seconds -> sec
60-3599 seconds -> min
1-23 hours -> hr
1-6 days -> d
1-4 weeks -> wk
1-11 months -> mo
1+ years -> yr
```

Months and years use average calendar durations:

```text
1 month = 30.436875 days
1 year  = 365.2425 days
```

This keeps sorting and filtering numeric and predictable.

## Archives

The plugin can calculate ages for entries inside ZIP-family archives when Total Commander passes a virtual archive path or a current archive path:

```text
C:\path\archive.zip\file.txt
```

Supported archive/container extensions:

```text
.zip .zipx .jar .war .ear .apk .docx .xlsx .pptx .odt .ods .odp .epub
```

Other archive formats, such as RAR and 7z, are not parsed directly by this plugin.

## Build

Install Visual Studio Build Tools with the C++ workload.

For 32-bit Total Commander, run:

```powershell
.\build.ps1 -Platform x86
```

That builds:

```text
dist\FileAge.wdx
dist\FileAgeWdx-x86.zip
```

For 64-bit Total Commander, run:

```powershell
.\build.ps1
```

That builds the 64-bit plugin:

```text
dist\FileAge.wdx64
dist\FileAgeWdx-x64.zip
```

## Install

For 32-bit Total Commander, open `dist\FileAgeWdx-x86.zip` in Total Commander and accept the plugin install prompt.

Manual install path:

```text
Configuration -> Options -> Plugins -> Content plugins -> Add
```

Choose `FileAge.wdx64` for 64-bit Total Commander, or `FileAge.wdx` for 32-bit Total Commander.

## Add the Column

Use Total Commander's custom columns configuration:

```text
Configuration -> Options -> Custom columns
```

Add a column using the `Age` field from this plugin, then choose the unit you want Total Commander to display.

## Implementation

The plugin exports the standard WDX functions:

```text
ContentGetSupportedField
ContentGetValue
ContentGetValueW
ContentGetDefaultSortOrder
ContentSendStateInformation
ContentSendStateInformationW
```

`ContentGetValueW` is implemented directly so Unicode file names work correctly. The ANSI entry point converts to Unicode and uses the same code path.
