Import-Module Pester

. $PSScriptRoot/../SubConfig-Helpers.ps1

Describe "ConvertTo-SecureStringValue" {
    It "converts a string without creating a character array" {
        $secure = ConvertTo-SecureStringValue "test-secret"
        try {
            if (!$secure.IsReadOnly()) {
                throw "SecureString is not read-only."
            }

            $native = [System.Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure)
            try {
                if ([System.Runtime.InteropServices.Marshal]::PtrToStringBSTR($native) -ne "test-secret") {
                    throw "SecureString roundtrip mismatch."
                }
            }
            finally {
                [System.Runtime.InteropServices.Marshal]::ZeroFreeBSTR($native)
            }
        }
        finally {
            $secure.Dispose()
        }
    }

    It "returns an existing SecureString unchanged" {
        $secure = [System.Security.SecureString]::new()
        try {
            if (![object]::ReferenceEquals((ConvertTo-SecureStringValue $secure), $secure)) {
                throw "SecureString instance changed."
            }
        }
        finally {
            $secure.Dispose()
        }
    }

    It "rejects unsupported input types" {
        $threw = $false
        try {
            ConvertTo-SecureStringValue 42
        }
        catch {
            $threw = $true
        }
        if (!$threw) {
            throw "Unsupported input did not throw."
        }
    }
}

Describe "Provisioner secret hook isolation" {
    It "removes the provisioner secret before New-TestResources hooks run" {
        $script = Get-Content "$PSScriptRoot/../New-TestResources.ps1" -Raw
        $removeIndex = $script.IndexOf("PSBoundParameters.Remove('ProvisionerApplicationSecret')")
        $hookIndex = $script.IndexOf('@PSBoundParameters', $removeIndex)

        if ($removeIndex -lt 0 -or $hookIndex -le $removeIndex) {
            throw "Provisioner secret is not removed before New-TestResources hooks."
        }
    }

    It "removes the provisioner secret before Remove-TestResources hooks run" {
        $script = Get-Content "$PSScriptRoot/../Remove-TestResources.ps1" -Raw
        $removeIndex = $script.IndexOf("PSBoundParameters.Remove('ProvisionerApplicationSecret')")
        $hookIndex = $script.IndexOf('@PSBoundParameters', $removeIndex)

        if ($removeIndex -lt 0 -or $hookIndex -le $removeIndex) {
            throw "Provisioner secret is not removed before Remove-TestResources hooks."
        }
    }
}
