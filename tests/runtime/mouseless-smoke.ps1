param(
    [switch]$ValidateOnly,
    [string]$EvidencePath,
    [string]$KeyboardEvidencePath
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

function Write-MouseEvidence($sender, $mouseEvent, [string]$phase) {
    if (!$EvidencePath) {
        return
    }
    $point = $sender.PointToScreen($mouseEvent.Location)
    $center = $sender.PointToScreen([System.Drawing.Point]::new(
        [int]($sender.Width / 2), [int]($sender.Height / 2)))
    $record = [ordered]@{
        utc = [DateTime]::UtcNow.ToString('o')
        window = $sender.FindForm().Text
        phase = $phase
        button = $mouseEvent.Button.ToString()
        x = $point.X
        y = $point.Y
        centerX = $center.X
        centerY = $center.Y
    }
    Add-Content -LiteralPath $EvidencePath -Encoding UTF8 -Value ($record | ConvertTo-Json -Compress)
}

function New-SmokeWindow([string]$title, [int]$x) {
    $form = [System.Windows.Forms.Form]::new()
    $form.Text = $title
    $form.StartPosition = 'Manual'
    $form.Location = [System.Drawing.Point]::new($x, 100)
    $form.ClientSize = [System.Drawing.Size]::new(330, 230)
    if ($KeyboardEvidencePath) {
        $form.KeyPreview = $true
        $form.add_KeyDown({ param($sender, $eventArgs) Write-KeyEvidence $sender $eventArgs 'down' })
        $form.add_KeyUp({ param($sender, $eventArgs) Write-KeyEvidence $sender $eventArgs 'up' })
    }

    $textBox = [System.Windows.Forms.TextBox]::new()
    $textBox.SetBounds(16, 16, 298, 24)
    $textBox.AccessibleName = 'Smoke text input'
    $form.Controls.Add($textBox)

    $count = [System.Windows.Forms.Label]::new()
    $count.SetBounds(16, 56, 298, 24)
    $count.Text = 'Left 0   Right 0'
    $form.Controls.Add($count)

    $button = [System.Windows.Forms.Button]::new()
    $button.SetBounds(16, 88, 298, 112)
    $button.Text = 'Safe click target'
    $button.Tag = [pscustomobject]@{ Left = 0; Right = 0; Count = $count }
    $button.add_MouseDown({
        param($sender, $eventArgs)
        Write-MouseEvidence $sender $eventArgs 'down'
        $counts = $sender.Tag
        switch ($eventArgs.Button) {
            'Left' { $counts.Left++ }
            'Right' { $counts.Right++ }
        }
        $counts.Count.Text = 'Left {0}   Right {1}' -f $counts.Left, $counts.Right
    })
    $button.add_MouseUp({
        param($sender, $eventArgs)
        Write-MouseEvidence $sender $eventArgs 'up'
    })
    $form.Controls.Add($button)
    return $form
}

function Write-KeyEvidence($sender, $keyEvent, [string]$phase) {
    $record = [ordered]@{
        utc = [DateTime]::UtcNow.ToString('o')
        window = $sender.Text
        phase = $phase
        key = $keyEvent.KeyCode.ToString()
        control = $keyEvent.Control
        alt = $keyEvent.Alt
        shift = $keyEvent.Shift
        capsLock = [System.Windows.Forms.Control]::IsKeyLocked([System.Windows.Forms.Keys]::CapsLock)
        layout = [System.Windows.Forms.InputLanguage]::CurrentInputLanguage.Culture.Name
    }
    Add-Content -LiteralPath $KeyboardEvidencePath -Encoding UTF8 -Value ($record | ConvertTo-Json -Compress)
}

$first = New-SmokeWindow 'win-vind smoke A' 80
$second = New-SmokeWindow 'win-vind smoke B' 430
try {
    if ($ValidateOnly) {
        if ($first.Controls.Count -ne 3 -or $second.Controls.Count -ne 3) {
            throw 'Could not create both smoke windows.'
        }
    }
    else {
        $second.Show()
        [System.Windows.Forms.Application]::Run($first)
    }
}
finally {
    $first.Dispose()
    $second.Dispose()
}
