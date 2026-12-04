param([switch]$ValidateOnly)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

function New-SmokeWindow([string]$title, [int]$x) {
    $form = [System.Windows.Forms.Form]::new()
    $form.Text = $title
    $form.StartPosition = 'Manual'
    $form.Location = [System.Drawing.Point]::new($x, 100)
    $form.ClientSize = [System.Drawing.Size]::new(330, 230)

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
        $counts = $sender.Tag
        switch ($eventArgs.Button) {
            'Left' { $counts.Left++ }
            'Right' { $counts.Right++ }
        }
        $counts.Count.Text = 'Left {0}   Right {1}' -f $counts.Left, $counts.Right
    })
    $form.Controls.Add($button)
    return $form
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
