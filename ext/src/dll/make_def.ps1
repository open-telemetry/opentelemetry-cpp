# Copyright The OpenTelemetry Authors
# SPDX-License-Identifier: Apache-2.0

param ($dumpbin, $bindir, $inputfile, $targetfile)
   
 "LIBRARY opentelemetry_cpp`r`nEXPORTS`r`n" > $targetfile
    
 # Decorated symbol names never contain whitespace, but the preprocessor may
 # insert some around expanded macros (cl /Zc:preprocessor does), so drop it.
 Get-ChildItem -Verbose -Path $bindir/sdk/*,$bindir/exporters/* -Include *.lib -Recurse | % { & "$dumpbin" /SYMBOLS $_ | Select-String -Pattern @(Get-Content -Verbose -Path "$inputfile" | % { $_ -replace '\s', '' } | Where-Object { $_ -ne '' } | % { "External\s+\|\s+(\?+[0-9]?$_[^\s]*)\s+\((.*)\)$" }) | % { "; $($_.matches.groups[2])`r`n$($_.matches.groups[1])" } >> $targetfile }
