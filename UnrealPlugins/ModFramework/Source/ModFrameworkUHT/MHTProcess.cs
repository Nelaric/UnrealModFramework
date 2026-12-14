// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using Microsoft.Extensions.Logging;

namespace Mod.UHT;

/// <summary>Owns a child process and forwards its diagnostics to UHT.</summary>
internal static class MHTProcess
{
	/// <summary>Runs a native analysis command and waits for process exit and output.</summary>
	/// <param name="logger">UHT destination for tool diagnostics and timing.</param>
	/// <param name="executable">Native tool to start.</param>
	/// <param name="arguments">Unquoted arguments to encode for the process.</param>
	/// <param name="workingDirectory">Directory used by the child process.</param>
	/// <param name="timeoutSeconds">Deadline for exit and stream completion.</param>
	/// <param name="description">Stage identified in timing and failure messages.</param>
	/// <param name="allowedExitCode">Additional nonzero status accepted by the caller.</param>
	/// <param name="environment">Environment passed to the child process.</param>
	/// <param name="standardOutput">Optional borrowed stream for stdout. When absent, output joins diagnostics.</param>
	/// <returns>The accepted process exit status.</returns>
	/// <exception cref="UhtException">The deadline expires or the process returns another status.</exception>
	internal static int Run(
		ILogger logger,
		string executable,
		IReadOnlyList<string> arguments,
		string workingDirectory,
		int timeoutSeconds,
		string description = "ModFramework MHT",
		int allowedExitCode = 0,
		IReadOnlyDictionary<string, string>? environment = null,
		Stream? standardOutput = null
	)
	{
		var elapsed = Stopwatch.StartNew();
		using ManagedProcessGroup group = new();
		using ManagedProcess process = new(
			group,
			executable,
			CommandLineArguments.Join(arguments),
			workingDirectory,
			environment,
			Array.Empty<byte>(),
			ProcessPriorityClass.Normal,
			flags: standardOutput == null ? ManagedProcessFlags.MergeOutputPipes : ManagedProcessFlags.None
		);
		using CancellationTokenSource deadline = new(TimeSpan.FromSeconds(timeoutSeconds));
		try
		{
			Task.WhenAll(
					process.WaitForExitAsync(deadline.Token),
					ForwardOutput(process.StdErrText, logger, deadline.Token),
					standardOutput == null ? Task.CompletedTask : process.CopyToAsync(standardOutput, deadline.Token)
				)
				.WaitAsync(deadline.Token)
				.GetAwaiter()
				.GetResult();
		}
		catch (OperationCanceledException)
		{
			throw new UhtException($"{description}: process exceeded {timeoutSeconds} seconds.");
		}
		if (process.ExitCode != 0 && process.ExitCode != allowedExitCode)
		{
			throw new UhtException(
				$"{description} failed with exit code {process.ExitCode}. See the process diagnostics above."
			);
		}
		logger.LogInformation("UMF timing {Stage} {Seconds:F3} s", description, elapsed.Elapsed.TotalSeconds);
		return process.ExitCode;
	}

	private static async Task ForwardOutput(StreamReader diagnostics, ILogger logger, CancellationToken cancellation)
	{
		while (await diagnostics.ReadLineAsync(cancellation) is string line)
		{
			logger.LogInformation("{MHTDiagnostic}", line);
		}
	}
}
