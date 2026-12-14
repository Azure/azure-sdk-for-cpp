Import-Module Pester

BeforeAll {
    . $PSScriptRoot/../SubConfig-Helpers.ps1

    function Get-PlainText([System.Security.SecureString] $secure) {
        return [System.Net.NetworkCredential]::new('', $secure).Password
    }

    function Test-Disposed([System.Security.SecureString] $secure) {
        # PowerShell suppresses property getter exceptions, so probe with a method call.
        try {
            $secure.Copy().Dispose()
            return $false
        }
        catch {
            return $_.Exception.InnerException -is [System.ObjectDisposedException]
        }
    }
}

Describe "ConvertTo-SecureStringValue" {
    It "converts a string to a read-only SecureString" {
        $secure = ConvertTo-SecureStringValue "test-secret"
        try {
            $secure.IsReadOnly() | Should -BeTrue
            Get-PlainText $secure | Should -BeExactly "test-secret"
        }
        finally {
            $secure.Dispose()
        }
    }

    It "returns an existing SecureString unchanged" {
        $secure = [System.Security.SecureString]::new()
        try {
            [object]::ReferenceEquals((ConvertTo-SecureStringValue $secure), $secure) | Should -BeTrue
        }
        finally {
            $secure.Dispose()
        }
    }

    It "rejects unsupported input types" {
        { ConvertTo-SecureStringValue 42 } | Should -Throw "*Expected a string or SecureString*"
    }
}

Describe "Provisioner secret handling" -Skip:(!(Get-Module -ListAvailable Az.Accounts) -or !(Get-Module -ListAvailable Az.Resources)) {
    BeforeAll {
        $expectedTenantId = '11111111-1111-1111-1111-111111111111'
        $expectedSubscriptionId = '22222222-2222-2222-2222-222222222222'
        $expectedProvisionerId = '33333333-3333-3333-3333-333333333333'
        $expectedProvisionerSecret = 'provisioner-test-secret'
        $capturedLogin = @{}

        # Stub the Azure cmdlets used by the scripts; functions take precedence over module cmdlets.
        $azureStubs = @{
            'Connect-AzAccount' = {
                $credential = $args | Where-Object { $_ -is [pscredential] } | Select-Object -First 1
                $capturedLogin.Credential = $credential
                $capturedLogin.PasswordMatches = $credential.GetNetworkCredential().Password -ceq $expectedProvisionerSecret
                [pscustomobject]@{ Context = [pscustomobject]@{ Account = $credential.UserName } }
            }
            'Get-AzContext' = {
                [pscustomobject]@{
                    Subscription = [pscustomobject]@{ Id = $expectedSubscriptionId; TenantId = $expectedTenantId }
                    Tenant = [pscustomobject]@{ Id = $expectedTenantId }
                    Account = [pscustomobject]@{ Type = 'ServicePrincipal'; Id = $expectedProvisionerId }
                    Environment = [pscustomobject]@{ Name = 'AzureCloud' }
                }
            }
            'Get-AzResourceGroup' = { throw 'Provided resource group does not exist.' }
            'New-AzResourceGroup' = { [pscustomobject]@{ ProvisioningState = 'Succeeded'; ResourceGroupName = 'rg-test'; Location = 'westus' } }
            'New-AzResourceGroupDeployment' = { [pscustomobject]@{ ProvisioningState = 'Succeeded'; Outputs = @{} } }
            'New-AzRoleAssignment' = { [pscustomobject]@{ RoleDefinitionName = 'Owner' } }
        }
        foreach ($name in 'Disable-AzContextAutosave', 'Disconnect-AzAccount', 'Get-AzKeyVault', 'Get-AzKeyVaultManagedHsm', 'Remove-AzResourceGroup', 'Select-AzContext') {
            $azureStubs[$name] = { }
        }
        foreach ($stub in $azureStubs.GetEnumerator()) {
            Set-Item -Path "function:$($stub.Key)" -Value $stub.Value
        }

        function Initialize-HookDirectory([string[]] $hookNames) {
            $directory = Join-Path $TestDrive ([guid]::NewGuid())
            $null = New-Item -ItemType Directory -Path $directory
            foreach ($hookName in $hookNames) {
                Set-Content -Path (Join-Path $directory $hookName) -Value 'Add-Content -Path "$PSScriptRoot/hook-args.txt" -Value ($args -join " ")'
            }
            return $directory
        }
    }

    BeforeEach {
        $capturedLogin.Clear()
    }

    It "authenticates with the provisioner secret without forwarding it to Remove-TestResources hooks" {
        $serviceDirectory = Initialize-HookDirectory 'remove-test-resources-pre.ps1'

        & $PSScriptRoot/../Remove-TestResources.ps1 -BaseName 'test' -ServiceDirectory $serviceDirectory `
            -TenantId $expectedTenantId -SubscriptionId $expectedSubscriptionId -ProvisionerApplicationId $expectedProvisionerId `
            -ProvisionerApplicationSecret $expectedProvisionerSecret -Force 6> $null

        $capturedLogin.PasswordMatches | Should -BeTrue
        Test-Disposed $capturedLogin.Credential.Password | Should -BeTrue
        $hookArgs = Get-Content (Join-Path $serviceDirectory 'hook-args.txt')
        $hookArgs | Should -HaveCount 1
        $hookArgs | Should -BeLike "*$expectedProvisionerId*"
        $hookArgs | Should -Not -BeLike '*ProvisionerApplicationSecret*'
        $hookArgs | Should -Not -BeLike "*$expectedProvisionerSecret*"
    }

    It "authenticates with the provisioner secret without forwarding it to New-TestResources hooks" {
        $serviceDirectory = Initialize-HookDirectory 'test-resources-pre.ps1', 'test-resources-post.ps1'
        Set-Content -Path (Join-Path $serviceDirectory 'test-resources.json') -Value '{"parameters": {}, "resources": []}'

        $null = & $PSScriptRoot/../New-TestResources.ps1 -BaseName 'test' -ServiceDirectory $serviceDirectory `
            -TenantId $expectedTenantId -SubscriptionId $expectedSubscriptionId -ProvisionerApplicationId $expectedProvisionerId `
            -ProvisionerApplicationOid $expectedProvisionerId -ProvisionerApplicationSecret $expectedProvisionerSecret `
            -TestApplicationId $expectedProvisionerId -TestApplicationOid $expectedProvisionerId -Location 'westus' -CI:$false -Force 3> $null 6> $null

        $capturedLogin.PasswordMatches | Should -BeTrue
        Test-Disposed $capturedLogin.Credential.Password | Should -BeTrue
        $hookArgs = Get-Content (Join-Path $serviceDirectory 'hook-args.txt')
        $hookArgs | Should -HaveCount 2
        $hookArgs | Should -Not -BeLike '*ProvisionerApplicationSecret*'
        $hookArgs | Should -Not -BeLike "*$expectedProvisionerSecret*"
    }
}