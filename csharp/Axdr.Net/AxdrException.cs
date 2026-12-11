using System;

namespace Axdr
{
    /// <summary>Ошибка нативной библиотеки (разбор, кодирование, недопустимый аргумент и т. д.).</summary>
    public sealed class AxdrException : Exception
    {
        public AxdrException(AxdrErrorCode errorCode, string message)
            : base(message)
        {
            ErrorCode = errorCode;
        }

        public AxdrErrorCode ErrorCode { get; }
    }
}
